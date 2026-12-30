/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * tinyfs.h - in-memory structures of the tinyfs kernel module.
 *
 * Lock order, outermost first (lockdep checks it):
 *
 *   inode->i_rwsem            VFS: names in a directory, writes and truncation of a file
 *   mapping->invalidate_lock  page cache against truncation
 *   folio lock                one folio of the page cache
 *   tinyfs_inode_info.i_map_sem   extents of one inode
 *   tinyfs_sb_info.s_alloc_lock   bitmaps and free counters
 *
 * Nothing allocates memory while it holds one of the last two: memory reclaim can start
 * writeback, and writeback takes both.
 */
#ifndef TINYFS_KERNEL_H
#define TINYFS_KERNEL_H

#include <linux/buffer_head.h>
#include <linux/fs.h>
#include <linux/mutex.h>
#include <linux/rwsem.h>
#include <linux/slab.h>

#include "tinyfs_format.h"

enum tinyfs_errors {
	TINYFS_ERRORS_CONTINUE,
	TINYFS_ERRORS_RO,
};

struct tinyfs_sb_info {
	struct tinyfs_layout	s_layout;
	u32			s_blocks_count;
	u32			s_inodes_count;
	enum tinyfs_errors	s_errors;	/* mount option errors= */
	bool			s_corrupted;

	struct buffer_head	*s_sbh;		/* block 0, pinned */
	struct tinyfs_super_block *s_ts;	/* points into s_sbh */

	struct mutex		s_alloc_lock;	/* protects everything below */
	struct buffer_head	**s_inode_map;	/* bitmap blocks, pinned while mounted */
	struct buffer_head	**s_block_map;
	u32			s_free_blocks;
	u32			s_free_inodes;
	u32			s_next_block;	/* where the next search starts */
	u32			s_next_inode;
};

#define TINYFS_MAX_ROOM	4096		/* blocks; see tinyfs_alloc_blocks() */

struct tinyfs_map_extent {		/* struct tinyfs_extent in CPU byte order */
	u32	log, phys, len;
};

struct tinyfs_inode_info {
	struct rw_semaphore	i_map_sem;	/* protects the extents */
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

/* alloc.c */
int tinyfs_sync_bitmaps(struct super_block *sb);
int tinyfs_load_bitmaps(struct super_block *sb);
void tinyfs_release_bitmaps(struct super_block *sb);
void tinyfs_mark_pinned_dirty(struct buffer_head *bh);
bool tinyfs_inode_in_use(struct super_block *sb, u32 ino);
bool tinyfs_blocks_in_use(struct super_block *sb, u32 block, u32 len);
int tinyfs_alloc_inode_number(struct super_block *sb, u32 *ino);
void tinyfs_free_inode_number(struct super_block *sb, u32 ino);
int tinyfs_alloc_blocks(struct super_block *sb, u32 goal, u32 room, u32 max, u32 *block,
			u32 *len);
void tinyfs_free_blocks(struct super_block *sb, u32 block, u32 len);
void __tinyfs_free_blocks(struct super_block *sb, u32 block, u32 len);

/* map.c */
int tinyfs_get_block(struct inode *inode, sector_t iblock, struct buffer_head *bh, int create);
void tinyfs_truncate_blocks(struct inode *inode, loff_t size);

/* inode.c */
extern const struct inode_operations tinyfs_file_inode_operations;
struct inode *tinyfs_iget(struct super_block *sb, u32 ino);
struct inode *tinyfs_new_inode(struct inode *dir, umode_t mode);
void tinyfs_set_ops(struct inode *inode);
int tinyfs_write_inode(struct inode *inode, struct writeback_control *wbc);
int tinyfs_sync_inode_metadata(struct inode *inode, struct writeback_control *wbc);
void tinyfs_evict_inode(struct inode *inode);

/* file.c */
extern const struct address_space_operations tinyfs_aops;
extern const struct file_operations tinyfs_file_operations;
int tinyfs_setsize(struct inode *inode, loff_t size);
int tinyfs_fsync(struct file *file, loff_t start, loff_t end, int datasync);

/* dir.c */
extern const struct file_operations tinyfs_dir_operations;
int tinyfs_find_entry(struct inode *dir, const struct qstr *name, u32 *ino, loff_t *pos);
int tinyfs_add_entry(struct inode *dir, const struct qstr *name, struct inode *inode);
int tinyfs_set_entry(struct inode *dir, loff_t pos, struct inode *inode);
int tinyfs_empty_dir(struct inode *dir);

/* namei.c */
extern const struct inode_operations tinyfs_dir_inode_operations;

#endif /* TINYFS_KERNEL_H */
