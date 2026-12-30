/* SPDX-License-Identifier: GPL-2.0-only OR BSD-3-Clause */
/*
 * tinyfs_format.h - on-disk format of tinyfs, shared by mkfs.tinyfs, the FUSE
 * server (src/05-tinyfs-fuse), and the kernel module (src/07-tinyfs-kernel).
 *
 * What it teaches: an on-disk format is an ABI. Every field has a fixed size, a
 * fixed offset, and a fixed byte order, and the structures have no hidden padding.
 *
 * Layout, in blocks of 4 KiB (tinyfs_compute_layout() is the only definition):
 *
 *   | super | inode bitmap | block bitmap | inode table | data ............ |
 *   0       1
 *
 * Rules that every implementation keeps, and that tinyfsck.py checks:
 *   - all integers are little-endian;
 *   - inode number N uses bit N of the inode bitmap and slot N of the inode table;
 *     number 0 is reserved, number 1 is the root directory;
 *   - block number N uses bit N of the block bitmap; metadata blocks are marked used;
 *   - bits past the end of a bitmap's valid range are set;
 *   - extents are sorted by logical block, do not overlap, and never lie beyond the
 *     last block of the file; a logical block without an extent is a hole (zeros);
 *   - the bytes between i_size and the end of the last block are zero;
 *   - a directory is an array of fixed-size entries; "." and ".." are not stored;
 *     the size of a directory is a multiple of the block size and has no hole;
 *   - the target of a symbolic link is in one data block, without a final NUL.
 */
#ifndef TINYFS_FORMAT_H
#define TINYFS_FORMAT_H

#include <linux/types.h>

#define TINYFS_MAGIC		0x53464e54	/* "TNFS" in a hex dump */
#define TINYFS_VERSION		1
#define TINYFS_BLOCK_SIZE	4096
#define TINYFS_BLOCK_BITS	12
#define TINYFS_BITS_PER_BLOCK	(TINYFS_BLOCK_SIZE * 8)

#define TINYFS_ROOT_INO		1
#define TINYFS_EXTENTS		16		/* extents per inode, no indirection */
#define TINYFS_NAME_LEN		122
#define TINYFS_SYMLINK_MAX	(TINYFS_BLOCK_SIZE - 1)
#define TINYFS_LINK_MAX		65000

#define TINYFS_MIN_BLOCKS	16
#define TINYFS_MAX_BLOCKS	(1U << 28)	/* 1 TiB */
#define TINYFS_MIN_INODES	16
#define TINYFS_MAX_INODES	(1U << 26)
#define TINYFS_MAX_FILE_BLOCKS	0xffffffffU
#define TINYFS_MAX_SIZE		((__u64)TINYFS_MAX_FILE_BLOCKS << TINYFS_BLOCK_BITS)

/* s_state */
#define TINYFS_STATE_CLEAN	0x0001		/* unmounted cleanly */
#define TINYFS_STATE_ERROR	0x0002		/* an implementation found corruption */

/* Block 0; the rest of the block is zero */
struct tinyfs_super_block {
	__le32	s_magic;
	__le16	s_version;
	__le16	s_state;
	__le32	s_block_size;
	__le32	s_blocks_count;		/* whole device, metadata included */
	__le32	s_inodes_count;		/* slots in the inode table, slot 0 included */
	__le32	s_free_blocks;		/* hints: exact only when the state is clean */
	__le32	s_free_inodes;
	__le32	s_inode_bitmap;		/* first block of each area */
	__le32	s_block_bitmap;
	__le32	s_inode_table;
	__le32	s_data_start;
	__le32	s_mount_count;
	__le64	s_write_time;		/* seconds since the epoch */
	__u8	s_uuid[16];
	char	s_label[16];		/* zero-padded, not always NUL-terminated */
};					/* 88 bytes */

struct tinyfs_extent {
	__le32	e_logical;		/* first block in the file */
	__le32	e_physical;		/* first block on the device */
	__le32	e_len;			/* in blocks, never 0 for an extent in use */
};

struct tinyfs_inode {
	__le16	i_mode;			/* type and permissions: S_IFREG, S_IFDIR, S_IFLNK */
	__le16	i_extent_count;		/* valid entries in i_extent[] */
	__le32	i_nlink;		/* directory: 2 + number of subdirectories */
	__le32	i_uid;
	__le32	i_gid;
	__le64	i_size;
	__le64	i_atime;
	__le64	i_mtime;
	__le64	i_ctime;
	__le32	i_atime_nsec;
	__le32	i_mtime_nsec;
	__le32	i_ctime_nsec;
	__le32	i_generation;		/* changes each time the slot is reused */
	struct tinyfs_extent i_extent[TINYFS_EXTENTS];
};					/* 64 + 16 * 12 = 256 bytes */

/* d_type */
#define TINYFS_FT_REG		1
#define TINYFS_FT_DIR		2
#define TINYFS_FT_LNK		3

struct tinyfs_dirent {
	__le32	d_ino;			/* 0: free slot */
	__u8	d_name_len;
	__u8	d_type;
	char	d_name[TINYFS_NAME_LEN];	/* zero-padded, no NUL at full length */
};					/* 128 bytes */

#define TINYFS_INODES_PER_BLOCK	(TINYFS_BLOCK_SIZE / 256)
#define TINYFS_DIRENT_SIZE	128
#define TINYFS_DIRENTS_PER_BLOCK (TINYFS_BLOCK_SIZE / TINYFS_DIRENT_SIZE)

_Static_assert(sizeof(struct tinyfs_super_block) == 88, "super block size");
_Static_assert(sizeof(struct tinyfs_extent) == 12, "extent size");
_Static_assert(sizeof(struct tinyfs_inode) == 256, "inode size");
_Static_assert(sizeof(struct tinyfs_dirent) == TINYFS_DIRENT_SIZE, "dirent size");

/* Position of each area, in CPU byte order */
struct tinyfs_layout {
	__u32	inode_bitmap, inode_bitmap_blocks;
	__u32	block_bitmap, block_bitmap_blocks;
	__u32	inode_table, inode_table_blocks;
	__u32	data_start;
};

/*
 * The two counts determine the whole layout. A reader computes it and compares it
 * with the positions in the super block, which rejects a crafted layout in one test.
 * The caller checks the counts against the limits above first: no overflow then.
 */
static inline void tinyfs_compute_layout(__u32 blocks, __u32 inodes,
					 struct tinyfs_layout *l)
{
	l->inode_bitmap = 1;
	l->inode_bitmap_blocks = (inodes + TINYFS_BITS_PER_BLOCK - 1) / TINYFS_BITS_PER_BLOCK;
	l->block_bitmap = l->inode_bitmap + l->inode_bitmap_blocks;
	l->block_bitmap_blocks = (blocks + TINYFS_BITS_PER_BLOCK - 1) / TINYFS_BITS_PER_BLOCK;
	l->inode_table = l->block_bitmap + l->block_bitmap_blocks;
	l->inode_table_blocks = (inodes + TINYFS_INODES_PER_BLOCK - 1) / TINYFS_INODES_PER_BLOCK;
	l->data_start = l->inode_table + l->inode_table_blocks;
}

#endif /* TINYFS_FORMAT_H */
