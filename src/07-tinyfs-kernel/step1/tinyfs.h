/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * tinyfs.h - in-memory structures of the tinyfs kernel module, read-only step.
 */
#ifndef TINYFS_KERNEL_H
#define TINYFS_KERNEL_H

#include <linux/buffer_head.h>
#include <linux/fs.h>
#include <linux/slab.h>

#include "tinyfs_format.h"

struct tinyfs_sb_info {
	struct tinyfs_layout	s_layout;
	u32			s_blocks_count;
	u32			s_inodes_count;

	struct buffer_head	*s_sbh;		/* block 0, pinned */
	struct tinyfs_super_block *s_ts;	/* points into s_sbh */
};

struct tinyfs_map_extent {		/* struct tinyfs_extent in CPU byte order */
	u32	log, phys, len;
};

struct tinyfs_inode_info {
	unsigned int		i_count;
	struct tinyfs_map_extent i_extent[TINYFS_EXTENTS];
	struct inode		vfs_inode;
};

static inline struct tinyfs_sb_info *TINYFS_SB(const struct super_block *sb)
{
	return sb->s_fs_info;
}

static inline struct tinyfs_inode_info *TINYFS_I(struct inode *inode)
{
	return container_of(inode, struct tinyfs_inode_info, vfs_inode);
}

/* super.c */
__printf(2, 3) void tinyfs_error(struct super_block *sb, const char *fmt, ...);

/* map.c */
int tinyfs_get_block(struct inode *inode, sector_t iblock, struct buffer_head *bh, int create);

/* inode.c */
struct inode *tinyfs_iget(struct super_block *sb, u32 ino);
void tinyfs_set_ops(struct inode *inode);

/* file.c */
extern const struct address_space_operations tinyfs_aops;
extern const struct file_operations tinyfs_file_operations;

/* dir.c */
extern const struct file_operations tinyfs_dir_operations;
int tinyfs_find_entry(struct inode *dir, const struct qstr *name, u32 *ino, loff_t *pos);

/* namei.c */
extern const struct inode_operations tinyfs_dir_inode_operations;

#endif /* TINYFS_KERNEL_H */
