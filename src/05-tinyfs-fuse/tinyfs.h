/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * tinyfs.h - interface between the two halves of the FUSE version of tinyfs.
 *
 *   disk.c     the filesystem: bitmaps, extents, directories. It knows nothing of FUSE.
 *   server.c   the FUSE low-level operations, reference counts, options, main loop.
 *
 * The kernel port (src/07-tinyfs-kernel) keeps the ideas of disk.c and replaces server.c.
 * Functions return 0 or a negative errno, as in the kernel. Locking is done by server.c.
 */
#ifndef TINYFS_H
#define TINYFS_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#include "tinyfs_format.h"

struct tfs {
	int fd;				/* image file or block device */
	bool ro;
	uint32_t blocks, inodes;
	struct tinyfs_layout l;
	uint8_t *meta;			/* mapping of blocks 0 to data_start - 1 */
	struct tinyfs_super_block *sb;	/* these four point into the mapping */
	uint8_t *inode_map, *block_map;
	struct tinyfs_inode *table;
	uint32_t free_blocks, free_inodes;
	uint32_t next_block, next_inode; /* where the next search starts */
};

/* A run of consecutive blocks; phys == 0 is a hole */
struct tfs_run {
	uint32_t phys, len;
	bool fresh;			/* just allocated: the content on disk is garbage */
};

int tfs_open(struct tfs *fs, const char *path, bool ro);
void tfs_close(struct tfs *fs);
void tfs_corrupt(struct tfs *fs, uint32_t ino, const char *why);

int tfs_iget(struct tfs *fs, uint32_t ino, struct tinyfs_inode **out);
int tfs_new_inode(struct tfs *fs, struct tinyfs_inode *dir, mode_t mode, uid_t uid, gid_t gid,
		  uint32_t *out);
void tfs_free_inode(struct tfs *fs, uint32_t ino);
void tfs_touch(struct tinyfs_inode *inode, bool mtime);

struct tfs_run tfs_map(const struct tinyfs_inode *inode, uint32_t lblk, uint32_t max);
int tfs_map_create(struct tfs *fs, struct tinyfs_inode *inode, uint32_t lblk, uint32_t max,
		   struct tfs_run *run);
int tfs_truncate(struct tfs *fs, struct tinyfs_inode *inode, uint64_t size);
uint32_t tfs_inode_blocks(const struct tinyfs_inode *inode);

int tfs_dir_read(struct tfs *fs, struct tinyfs_inode *dir, uint32_t slot, struct tinyfs_dirent *de);
int tfs_dir_find(struct tfs *fs, struct tinyfs_inode *dir, const char *name, uint32_t *slot,
		 uint32_t *ino);
int tfs_dir_add(struct tfs *fs, struct tinyfs_inode *dir, const char *name, uint32_t ino, mode_t mode);
int tfs_dir_set(struct tfs *fs, struct tinyfs_inode *dir, uint32_t slot, uint32_t ino, mode_t mode);
int tfs_dir_empty(struct tfs *fs, struct tinyfs_inode *dir);

int tfs_pread(struct tfs *fs, void *buf, size_t len, uint64_t pos);
int tfs_pwrite(struct tfs *fs, const void *buf, size_t len, uint64_t pos);
int tfs_zero(struct tfs *fs, uint64_t pos, size_t len);

#endif /* TINYFS_H */
