// SPDX-License-Identifier: GPL-2.0-only
/*
 * inode.c - from the inode table to struct inode and back.
 *
 * What it teaches: iget_locked() and the I_NEW protocol, the validation of an inode
 * before the VFS can see it, writeback of inodes, and what replaces FORGET: eviction.
 */
#include <linux/pagemap.h>
#include <linux/random.h>
#include <linux/writeback.h>

#include "tinyfs.h"

static struct tinyfs_inode *tinyfs_raw_inode(struct super_block *sb, u32 ino,
					     struct buffer_head **bh)
{
	*bh = sb_bread(sb, TINYFS_SB(sb)->s_layout.inode_table + ino / TINYFS_INODES_PER_BLOCK);
	if (!*bh)
		return NULL;
	return (struct tinyfs_inode *)(*bh)->b_data + ino % TINYFS_INODES_PER_BLOCK;
}

/* Every field that the module uses later is checked here. Returns NULL if all is well. */
static const char *tinyfs_check_inode(struct super_block *sb, const struct tinyfs_inode *raw)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	umode_t mode = le16_to_cpu(raw->i_mode);
	unsigned int count = le16_to_cpu(raw->i_extent_count), i;
	u64 size = le64_to_cpu(raw->i_size), end = 0, last, mapped = 0;

	if (!S_ISREG(mode) && !S_ISDIR(mode) && !S_ISLNK(mode))
		return "invalid mode";
	if (!raw->i_nlink || (S_ISDIR(mode) && le32_to_cpu(raw->i_nlink) < 2))
		return "link count too low";
	if (le32_to_cpu(raw->i_atime_nsec) >= NSEC_PER_SEC ||
	    le32_to_cpu(raw->i_mtime_nsec) >= NSEC_PER_SEC ||
	    le32_to_cpu(raw->i_ctime_nsec) >= NSEC_PER_SEC)
		return "invalid time";
	if (size > sb->s_maxbytes)
		return "invalid size";
	if (count > TINYFS_EXTENTS)
		return "too many extents";
	last = (size + TINYFS_BLOCK_SIZE - 1) >> TINYFS_BLOCK_BITS;
	for (i = 0; i < count; i++) {
		/* 64-bit sums: a 32-bit sum could wrap around and pass the test. */
		u64 log = le32_to_cpu(raw->i_extent[i].e_logical);
		u64 phys = le32_to_cpu(raw->i_extent[i].e_physical);
		u64 len = le32_to_cpu(raw->i_extent[i].e_len);

		if (!len || log < end || log + len > last)
			return "invalid logical range";
		if (phys < sbi->s_layout.data_start || phys + len > sbi->s_blocks_count)
			return "extent outside the data area";
		if (!tinyfs_blocks_in_use(sb, phys, len))
			return "extent over free blocks";
		end = log + len;
		mapped += len;
	}
	if (S_ISDIR(mode) && (size % TINYFS_BLOCK_SIZE || mapped != last))
		return "invalid directory size";
	if (S_ISLNK(mode) && (!size || size > TINYFS_SYMLINK_MAX || mapped != 1))
		return "invalid symbolic link";
	return NULL;
}

void tinyfs_set_ops(struct inode *inode)
{
	inode->i_mapping->a_ops = &tinyfs_aops;
	switch (inode->i_mode & S_IFMT) {
	case S_IFREG:
		inode->i_op = &tinyfs_file_inode_operations;
		inode->i_fop = &tinyfs_file_operations;
		break;
	case S_IFDIR:
		inode->i_op = &tinyfs_dir_inode_operations;
		inode->i_fop = &tinyfs_dir_operations;
		break;
	case S_IFLNK:
		inode->i_op = &page_symlink_inode_operations;
		inode_nohighmem(inode);		/* the target is used without a mapping */
		break;
	}
}

struct inode *tinyfs_iget(struct super_block *sb, u32 ino)
{
	struct tinyfs_inode_info *ti;
	struct tinyfs_inode *raw;
	struct buffer_head *bh;
	struct inode *inode;
	const char *why;
	unsigned int i;

	if (ino < TINYFS_ROOT_INO || ino >= TINYFS_SB(sb)->s_inodes_count) {
		tinyfs_error(sb, "inode number %u out of range", ino);
		return ERR_PTR(-EFSCORRUPTED);
	}
	inode = iget_locked(sb, ino);
	if (!inode)
		return ERR_PTR(-ENOMEM);
	if (!(inode_state_read_once(inode) & I_NEW))
		return inode;			/* cached: already checked */

	raw = tinyfs_raw_inode(sb, ino, &bh);
	if (!raw) {
		iget_failed(inode);
		return ERR_PTR(-EIO);
	}
	why = tinyfs_inode_in_use(sb, ino) ? tinyfs_check_inode(sb, raw) : "free inode";
	if (why) {
		tinyfs_error(sb, "inode %u: %s", ino, why);
		brelse(bh);
		iget_failed(inode);
		return ERR_PTR(-EFSCORRUPTED);
	}

	inode->i_mode = le16_to_cpu(raw->i_mode);
	i_uid_write(inode, le32_to_cpu(raw->i_uid));
	i_gid_write(inode, le32_to_cpu(raw->i_gid));
	set_nlink(inode, le32_to_cpu(raw->i_nlink));
	inode->i_size = le64_to_cpu(raw->i_size);
	inode->i_generation = le32_to_cpu(raw->i_generation);
	inode_set_atime(inode, le64_to_cpu(raw->i_atime), le32_to_cpu(raw->i_atime_nsec));
	inode_set_mtime(inode, le64_to_cpu(raw->i_mtime), le32_to_cpu(raw->i_mtime_nsec));
	inode_set_ctime(inode, le64_to_cpu(raw->i_ctime), le32_to_cpu(raw->i_ctime_nsec));

	ti = TINYFS_I(inode);
	ti->i_count = le16_to_cpu(raw->i_extent_count);
	for (i = 0; i < ti->i_count; i++) {
		ti->i_extent[i].log = le32_to_cpu(raw->i_extent[i].e_logical);
		ti->i_extent[i].phys = le32_to_cpu(raw->i_extent[i].e_physical);
		ti->i_extent[i].len = le32_to_cpu(raw->i_extent[i].e_len);
		inode_add_bytes(inode, (loff_t)ti->i_extent[i].len << inode->i_blkbits);
	}
	brelse(bh);
	tinyfs_set_ops(inode);
	unlock_new_inode(inode);
	return inode;
}

/* A new inode, still locked with I_NEW: d_instantiate_new() publishes it. */
struct inode *tinyfs_new_inode(struct inode *dir, umode_t mode)
{
	struct super_block *sb = dir->i_sb;
	struct inode *inode = new_inode(sb);
	u32 ino;
	int err;

	if (!inode)
		return ERR_PTR(-ENOMEM);
	err = tinyfs_alloc_inode_number(sb, &ino);
	if (err)
		goto fail;
	inode->i_ino = ino;
	inode_init_owner(&nop_mnt_idmap, inode, dir, mode);
	simple_inode_init_ts(inode);
	inode->i_generation = get_random_u32();
	if (insert_inode_locked(inode) < 0) {	/* cached, but free in the bitmap */
		tinyfs_error(sb, "inode %u is in use and marked free", ino);
		err = -EFSCORRUPTED;
		goto fail;
	}
	tinyfs_set_ops(inode);
	mark_inode_dirty(inode);
	return inode;
fail:
	make_bad_inode(inode);			/* eviction must not free the number */
	iput(inode);
	return ERR_PTR(err);
}

/*
 * Copy the inode to the buffer of its table block. The block is written later, by the
 * flusher or by tinyfs_sync_inode_metadata().
 */
int tinyfs_write_inode(struct inode *inode, struct writeback_control *wbc)
{
	struct tinyfs_inode_info *ti = TINYFS_I(inode);
	struct tinyfs_inode copy = {}, *raw;
	struct buffer_head *bh;
	u32 last;
	unsigned int i, n = 0;

	raw = tinyfs_raw_inode(inode->i_sb, inode->i_ino, &bh);
	if (!raw)
		return -EIO;
	copy.i_mode = cpu_to_le16(inode->i_mode);
	copy.i_nlink = cpu_to_le32(inode->i_nlink);
	copy.i_uid = cpu_to_le32(i_uid_read(inode));
	copy.i_gid = cpu_to_le32(i_gid_read(inode));
	copy.i_generation = cpu_to_le32(inode->i_generation);
	copy.i_atime = cpu_to_le64(inode_get_atime_sec(inode));
	copy.i_mtime = cpu_to_le64(inode_get_mtime_sec(inode));
	copy.i_ctime = cpu_to_le64(inode_get_ctime_sec(inode));
	copy.i_atime_nsec = cpu_to_le32(inode_get_atime_nsec(inode));
	copy.i_mtime_nsec = cpu_to_le32(inode_get_mtime_nsec(inode));
	copy.i_ctime_nsec = cpu_to_le32(inode_get_ctime_nsec(inode));

	down_read(&ti->i_map_sem);
	copy.i_size = cpu_to_le64(i_size_read(inode));
	last = (le64_to_cpu(copy.i_size) + TINYFS_BLOCK_SIZE - 1) >> TINYFS_BLOCK_BITS;
	for (i = 0; i < ti->i_count; i++) {
		const struct tinyfs_map_extent *e = &ti->i_extent[i];

		/* A write in progress has blocks after i_size: they do not exist on disk yet. */
		if (e->log >= last)
			break;
		copy.i_extent[i].e_logical = cpu_to_le32(e->log);
		copy.i_extent[i].e_physical = cpu_to_le32(e->phys);
		copy.i_extent[i].e_len = cpu_to_le32(min(e->len, last - e->log));
		n++;
	}
	copy.i_extent_count = cpu_to_le16(n);
	up_read(&ti->i_map_sem);

	lock_buffer(bh);			/* wait for a write in flight: no torn inode */
	*raw = copy;
	unlock_buffer(bh);
	mark_buffer_dirty(bh);
	brelse(bh);
	set_inode_metadata_writeback(inode);	/* fsync() must wait for this block */
	return 0;
}

/* Write the table block of an inode and wait. The VFS calls it for fsync(). */
int tinyfs_sync_inode_metadata(struct inode *inode, struct writeback_control *wbc)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(inode->i_sb);
	struct buffer_head *bh;
	int err = 0;

	/* A block that is not cached is neither dirty nor being written. */
	bh = sb_find_get_block_nonatomic(inode->i_sb, sbi->s_layout.inode_table +
					 inode->i_ino / TINYFS_INODES_PER_BLOCK);
	if (!bh)
		return 0;
	sync_dirty_buffer(bh);
	if (buffer_write_io_error(bh))
		err = -EIO;
	brelse(bh);
	return err;
}

/*
 * The last reference is gone. When the last name is gone too, free the blocks, then the
 * number: this is the work of the last FORGET in the FUSE server.
 */
void tinyfs_evict_inode(struct inode *inode)
{
	struct super_block *sb = inode->i_sb;
	bool delete = !inode->i_nlink && !is_bad_inode(inode) && !sb_rdonly(sb);

	truncate_inode_pages_final(&inode->i_data);
	if (delete) {
		sb_start_intwrite(sb);		/* close() on a frozen filesystem */
		inode->i_size = 0;
		tinyfs_truncate_blocks(inode, 0);
		tinyfs_write_inode(inode, NULL);
	}
	clear_inode(inode);
	if (delete) {
		tinyfs_free_inode_number(sb, inode->i_ino);
		sb_end_intwrite(sb);
	}
}
