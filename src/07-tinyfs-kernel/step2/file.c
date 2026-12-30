// SPDX-License-Identifier: GPL-2.0-only
/*
 * file.c - file data, read-only in this step.
 *
 * What it teaches: a filesystem that has get_block() reads files through the page cache
 * with no code of its own. The directories already use the same mapping for writing, so
 * dirty folios and writepages appear here before write() does.
 */
#include <linux/buffer_head.h>
#include <linux/mpage.h>
#include <linux/pagemap.h>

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

static sector_t tinyfs_bmap(struct address_space *mapping, sector_t block)
{
	return generic_block_bmap(mapping, block, tinyfs_get_block);
}

/* Directories need it: tinyfs_add_entry() makes their folios dirty. */
static int tinyfs_writepages(struct address_space *mapping, struct writeback_control *wbc)
{
	return mpage_writepages(mapping, wbc, tinyfs_get_block);
}

const struct address_space_operations tinyfs_aops = {
	.read_folio		= tinyfs_read_folio,
	.readahead		= tinyfs_readahead,
	.writepages		= tinyfs_writepages,
	.dirty_folio		= block_dirty_folio,
	.invalidate_folio	= block_invalidate_folio,
	.migrate_folio		= buffer_migrate_folio,
	.is_partially_uptodate	= block_is_partially_uptodate,
	.error_remove_folio	= generic_error_remove_folio,
	.bmap			= tinyfs_bmap,
};

/* The blocks cannot be freed yet, so the size cannot change. */
static int tinyfs_setattr(const struct mnt_idmap *idmap, struct dentry *dentry, struct iattr *attr)
{
	if (attr->ia_valid & ATTR_SIZE)
		return -EOPNOTSUPP;
	return simple_setattr(&nop_mnt_idmap, dentry, attr);
}

const struct inode_operations tinyfs_file_inode_operations = {
	.setattr	= tinyfs_setattr,
};

/* ---- file operations -------------------------------------------------------------- */

const struct file_operations tinyfs_file_operations = {
	.llseek		= generic_file_llseek,
	.read_iter	= generic_file_read_iter,
	.mmap_prepare	= generic_file_readonly_mmap_prepare,
	.fsync		= simple_fsync,
	.splice_read	= filemap_splice_read,
};
