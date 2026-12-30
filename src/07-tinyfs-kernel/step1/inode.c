// SPDX-License-Identifier: GPL-2.0-only
/*
 * inode.c - from the inode table to struct inode.
 *
 * What it teaches: iget_locked() and the I_NEW protocol, and the validation of an inode
 * before the VFS can see it.
 */
#include <linux/pagemap.h>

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
	why = tinyfs_check_inode(sb, raw);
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
