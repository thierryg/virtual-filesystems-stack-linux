// SPDX-License-Identifier: GPL-2.0-only
/*
 * map.c - from a block of a file to a block of the device.
 *
 * What it teaches: get_block(), the only function that the generic page cache code needs
 * from a simple filesystem.
 */
#include "tinyfs.h"

/* Index of the first extent that ends after @lblk. */
static unsigned int find_extent(const struct tinyfs_inode_info *ti, u32 lblk)
{
	unsigned int i;

	for (i = 0; i < ti->i_count; i++)
		if (lblk < ti->i_extent[i].log + ti->i_extent[i].len)
			break;
	return i;
}

/* Returns true when @lblk is mapped. *len is the length of the run or of the hole. */
static bool lookup_block(const struct tinyfs_inode_info *ti, u32 lblk, u32 *phys, u32 *len)
{
	unsigned int i = find_extent(ti, lblk);
	const struct tinyfs_map_extent *e = &ti->i_extent[i];

	if (i == ti->i_count) {
		*len = U32_MAX - lblk;
		return false;
	}
	if (lblk < e->log) {
		*len = e->log - lblk;
		return false;
	}
	*phys = e->phys + (lblk - e->log);
	*len = e->len - (lblk - e->log);
	return true;
}

/*
 * Map block @iblock of the file. bh->b_size is the length that the caller wants, and on
 * return the length that is mapped. A hole leaves the buffer unmapped. The extents never
 * change in this step, so there is no lock.
 */
int tinyfs_get_block(struct inode *inode, sector_t iblock, struct buffer_head *bh, int create)
{
	struct tinyfs_inode_info *ti = TINYFS_I(inode);
	u32 max = bh->b_size >> inode->i_blkbits, phys, len;

	if (create)
		return -EROFS;
	if (iblock >= TINYFS_MAX_FILE_BLOCKS || !lookup_block(ti, iblock, &phys, &len))
		return 0;
	map_bh(bh, inode->i_sb, phys);
	bh->b_size = (size_t)min(max, len) << inode->i_blkbits;
	return 0;
}
