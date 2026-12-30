// SPDX-License-Identifier: GPL-2.0-only
/*
 * map.c - from a block of a file to a block of the device.
 *
 * What it teaches: get_block(), the only function that the generic page cache code needs
 * from a simple filesystem, and the lock that protects the mapping.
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

/* Record a new run at position @i, merged with its neighbors when possible. */
static int insert_extent(struct tinyfs_inode_info *ti, unsigned int i, u32 log, u32 phys, u32 len)
{
	struct tinyfs_map_extent *prev = i > 0 ? &ti->i_extent[i - 1] : NULL;
	struct tinyfs_map_extent *next = i < ti->i_count ? &ti->i_extent[i] : NULL;

	if (prev && (prev->log + prev->len != log || prev->phys + prev->len != phys))
		prev = NULL;
	if (next && (log + len != next->log || phys + len != next->phys))
		next = NULL;

	if (prev) {
		prev->len += len;
		if (next) {
			prev->len += next->len;
			memmove(next, next + 1, (ti->i_count - i - 1) * sizeof(*next));
			ti->i_count--;
		}
	} else if (next) {
		next->log = log;
		next->phys = phys;
		next->len += len;
	} else {
		if (ti->i_count == TINYFS_EXTENTS)
			return -EFBIG;
		memmove(&ti->i_extent[i + 1], &ti->i_extent[i],
			(ti->i_count - i) * sizeof(ti->i_extent[0]));
		ti->i_extent[i] = (struct tinyfs_map_extent){ log, phys, len };
		ti->i_count++;
	}
	return 0;
}

static int allocate_run(struct inode *inode, u32 lblk, u32 max, u32 *phys, u32 *len)
{
	struct tinyfs_inode_info *ti = TINYFS_I(inode);
	unsigned int i = find_extent(ti, lblk);
	/* The more extents the file has, the more room the next one gets. */
	u32 room = ti->i_count ? min(8U << ti->i_count, TINYFS_MAX_ROOM) : 0;
	u32 goal = 0;
	int err;

	lockdep_assert_held_write(&ti->i_map_sem);
	if (i > 0) {
		/* Leave room for a hole: when it is filled later, the extents can merge. */
		const struct tinyfs_map_extent *prev = &ti->i_extent[i - 1];

		if (check_add_overflow(prev->phys, lblk - prev->log, &goal))
			goal = 0;
	}
	err = tinyfs_alloc_blocks(inode->i_sb, goal, room, max, phys, len);
	if (err)
		return err;
	err = insert_extent(ti, i, lblk, *phys, *len);
	if (err)
		tinyfs_free_blocks(inode->i_sb, *phys, *len);
	return err;
}

/*
 * Map block @iblock of the file. bh->b_size is the length that the caller wants, and on
 * return the length that is mapped. A hole leaves the buffer unmapped, unless @create.
 */
int tinyfs_get_block(struct inode *inode, sector_t iblock, struct buffer_head *bh, int create)
{
	struct tinyfs_inode_info *ti = TINYFS_I(inode);
	u32 max = bh->b_size >> inode->i_blkbits, phys, len;
	bool mapped, new = false;
	int err = 0;

	if (iblock >= TINYFS_MAX_FILE_BLOCKS)
		return create ? -EFBIG : 0;

	down_read(&ti->i_map_sem);
	mapped = lookup_block(ti, iblock, &phys, &len);
	up_read(&ti->i_map_sem);

	if (!mapped) {
		if (!create)
			return 0;
		down_write(&ti->i_map_sem);
		/* Another task can have filled the hole while no lock was held. */
		if (!lookup_block(ti, iblock, &phys, &len)) {
			err = allocate_run(inode, iblock, min(max, len), &phys, &len);
			new = !err;
		}
		up_write(&ti->i_map_sem);
		if (err)
			return err;
	}
	if (new) {
		inode_add_bytes(inode, (loff_t)len << inode->i_blkbits);
		mark_inode_dirty(inode);
		set_buffer_new(bh);	/* the caller clears what it does not write */
	}
	map_bh(bh, inode->i_sb, phys);
	bh->b_size = (size_t)min(max, len) << inode->i_blkbits;
	return 0;
}

/*
 * Free the blocks after @size. The caller has removed the page cache of the range, and
 * holds i_rwsem and invalidate_lock, or the last reference: no new block can appear.
 */
void tinyfs_truncate_blocks(struct inode *inode, loff_t size)
{
	struct tinyfs_inode_info *ti = TINYFS_I(inode);
	struct tinyfs_sb_info *sbi = TINYFS_SB(inode->i_sb);
	u32 first = (size + TINYFS_BLOCK_SIZE - 1) >> TINYFS_BLOCK_BITS;
	loff_t freed = 0;

#ifdef TINYFS_WRONG_LOCK_ORDER
	/* Wrong on purpose (make WRONG_LOCK_ORDER=y): get_block() nests them the other way. */
	mutex_lock(&sbi->s_alloc_lock);
	down_write(&ti->i_map_sem);
#else
	down_write(&ti->i_map_sem);
	mutex_lock(&sbi->s_alloc_lock);
#endif
	while (ti->i_count) {
		struct tinyfs_map_extent *e = &ti->i_extent[ti->i_count - 1];
		u32 keep = e->log < first ? min(first - e->log, e->len) : 0;

		if (keep == e->len)
			break;
		__tinyfs_free_blocks(inode->i_sb, e->phys + keep, e->len - keep);
		freed += e->len - keep;
		e->len = keep;
		if (keep)
			break;
		ti->i_count--;
	}
	mutex_unlock(&sbi->s_alloc_lock);
	up_write(&ti->i_map_sem);

	if (freed) {
		inode_sub_bytes(inode, freed << inode->i_blkbits);
		mark_inode_dirty(inode);
	}
}
