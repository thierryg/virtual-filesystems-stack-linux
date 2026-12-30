// SPDX-License-Identifier: GPL-2.0-only
/*
 * file.c - file data through the page cache.
 *
 * What it teaches: with get_block(), the generic code does the copies, the readahead, and
 * the writeback. What stays here is everything about the end of the file: blocks left by
 * a failed write, bytes after i_size, truncation, and holes under a shared mapping.
 */
#include <linux/blkdev.h>
#include <linux/buffer_head.h>
#include <linux/mm.h>
#include <linux/mpage.h>
#include <linux/pagemap.h>
#include <linux/uio.h>

#include "tinyfs.h"

/* ---- address space ---------------------------------------------------------------- */

static int tinyfs_read_folio(struct file *file, struct folio *folio)
{
	return mpage_read_folio(folio, tinyfs_get_block);
}

static void tinyfs_readahead(struct readahead_control *rac)
{
	mpage_readahead(rac, tinyfs_get_block);
}

static int tinyfs_writepages(struct address_space *mapping, struct writeback_control *wbc)
{
	return mpage_writepages(mapping, wbc, tinyfs_get_block);
}

/* A write failed or was short: give back the blocks allocated after the end of the file. */
static void tinyfs_write_failed(struct address_space *mapping, loff_t to)
{
	struct inode *inode = mapping->host;

	if (to > inode->i_size) {
		filemap_invalidate_lock(mapping);
		truncate_pagecache(inode, inode->i_size);
		tinyfs_truncate_blocks(inode, inode->i_size);
		filemap_invalidate_unlock(mapping);
	}
}

static int tinyfs_write_begin(const struct kiocb *iocb, struct address_space *mapping, loff_t pos,
			      unsigned int len, struct folio **foliop, void **fsdata)
{
	int err = block_write_begin(mapping, pos, len, foliop, tinyfs_get_block);

	if (err)
		tinyfs_write_failed(mapping, pos + len);
	return err;
}

static int tinyfs_write_end(const struct kiocb *iocb, struct address_space *mapping, loff_t pos,
			    unsigned int len, unsigned int copied, struct folio *folio, void *fsdata)
{
	int ret = generic_write_end(iocb, mapping, pos, len, copied, folio, fsdata);

	if (ret < len)
		tinyfs_write_failed(mapping, pos + len);
	return ret;
}

static sector_t tinyfs_bmap(struct address_space *mapping, sector_t block)
{
	return generic_block_bmap(mapping, block, tinyfs_get_block);
}

const struct address_space_operations tinyfs_aops = {
	.read_folio		= tinyfs_read_folio,
	.readahead		= tinyfs_readahead,
	.writepages		= tinyfs_writepages,
	.write_begin		= tinyfs_write_begin,
	.write_end		= tinyfs_write_end,
	.dirty_folio		= block_dirty_folio,
	.invalidate_folio	= block_invalidate_folio,
	.migrate_folio		= buffer_migrate_folio,
	.is_partially_uptodate	= block_is_partially_uptodate,
	.error_remove_folio	= generic_error_remove_folio,
	.bmap			= tinyfs_bmap,
};

/* ---- size ------------------------------------------------------------------------- */

/*
 * Clear the bytes between the end of the file and the end of its last block. They are
 * zero on disk, but a shared mapping can have changed them in the page cache. Do it before
 * the file grows, or these bytes become file data. i_rwsem is held.
 */
static int tinyfs_clear_tail(struct inode *inode)
{
	return block_truncate_page(inode->i_mapping, inode->i_size, tinyfs_get_block);
}

int tinyfs_setsize(struct inode *inode, loff_t size)
{
	int err;

	if (size > inode->i_size)
		err = tinyfs_clear_tail(inode);
	else
		err = block_truncate_page(inode->i_mapping, size, tinyfs_get_block);
	if (err)
		return err;

	/* Keep page faults and readahead away until the blocks are freed. */
	filemap_invalidate_lock(inode->i_mapping);
	truncate_setsize(inode, size);
	tinyfs_truncate_blocks(inode, size);
	filemap_invalidate_unlock(inode->i_mapping);

	inode_set_mtime_to_ts(inode, inode_set_ctime_current(inode));
	mark_inode_dirty(inode);
	return 0;
}

static int tinyfs_setattr(const struct mnt_idmap *idmap, struct dentry *dentry, struct iattr *attr)
{
	struct inode *inode = d_inode(dentry);
	int err;

	err = setattr_prepare(&nop_mnt_idmap, dentry, attr);
	if (err)
		return err;
	if ((attr->ia_valid & ATTR_SIZE) && attr->ia_size != i_size_read(inode)) {
		err = inode_newsize_ok(inode, attr->ia_size);
		if (!err)
			err = tinyfs_setsize(inode, attr->ia_size);
		if (err)
			return err;
	}
	setattr_copy(&nop_mnt_idmap, inode, attr);
	mark_inode_dirty(inode);
	return 0;
}

const struct inode_operations tinyfs_file_inode_operations = {
	.setattr	= tinyfs_setattr,
};

/* ---- file operations -------------------------------------------------------------- */

static ssize_t tinyfs_write_iter(struct kiocb *iocb, struct iov_iter *from)
{
	struct inode *inode = file_inode(iocb->ki_filp);
	ssize_t ret;
	int err = 0;

	inode_lock(inode);
	ret = generic_write_checks(iocb, from);
	if (ret > 0) {
		if (iocb->ki_pos > inode->i_size)
			err = tinyfs_clear_tail(inode);
		ret = err ? err : __generic_file_write_iter(iocb, from);
	}
	inode_unlock(inode);
	if (ret > 0)
		ret = generic_write_sync(iocb, ret);	/* O_SYNC, RWF_DSYNC */
	return ret;
}

/*
 * First write to a clean page of a shared mapping. Fill a hole now, when an error can
 * still be reported with SIGBUS: during writeback nobody is left to receive ENOSPC.
 */
static vm_fault_t tinyfs_page_mkwrite(struct vm_fault *vmf)
{
	struct inode *inode = file_inode(vmf->vma->vm_file);
	int err;

	sb_start_pagefault(inode->i_sb);
	file_update_time(vmf->vma->vm_file);
	filemap_invalidate_lock_shared(inode->i_mapping);
	err = block_page_mkwrite(vmf->vma, vmf, tinyfs_get_block);
	filemap_invalidate_unlock_shared(inode->i_mapping);
	sb_end_pagefault(inode->i_sb);
	return vmf_fs_error(err);
}

static const struct vm_operations_struct tinyfs_vm_operations = {
	.fault		= filemap_fault,
	.map_pages	= filemap_map_pages,
	.page_mkwrite	= tinyfs_page_mkwrite,
};

static int tinyfs_mmap_prepare(struct vm_area_desc *desc)
{
	file_accessed(desc->file);
	desc->vm_ops = &tinyfs_vm_operations;
	return 0;
}

/* Data, then the inode, then the bitmaps, then the cache of the device. */
int tinyfs_fsync(struct file *file, loff_t start, loff_t end, int datasync)
{
	struct super_block *sb = file_inode(file)->i_sb;
	int err = simple_fsync_noflush(file, start, end, datasync);

	if (!err)
		err = tinyfs_sync_bitmaps(sb);
	if (!err)
		err = blkdev_issue_flush(sb->s_bdev);
	return err;
}

const struct file_operations tinyfs_file_operations = {
	.llseek		= generic_file_llseek,
	.read_iter	= generic_file_read_iter,
	.write_iter	= tinyfs_write_iter,
	.mmap_prepare	= tinyfs_mmap_prepare,
	.fsync		= tinyfs_fsync,
	.splice_read	= filemap_splice_read,
	.splice_write	= iter_file_splice_write,
};
