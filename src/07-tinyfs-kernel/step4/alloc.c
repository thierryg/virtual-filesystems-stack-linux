// SPDX-License-Identifier: GPL-2.0-only
/*
 * alloc.c - the two bitmaps of tinyfs.
 *
 * What it teaches: on-disk bitmaps that stay pinned in the buffer cache, one mutex around
 * them, and checks that turn a corrupted bitmap into an error instead of an oops.
 */
#include "tinyfs.h"

/*
 * A pinned buffer is the only current copy. After a failed write the buffer cache clears
 * its uptodate bit: set it again before the next change (compare fs/minix/bitmap.c).
 */
void tinyfs_mark_pinned_dirty(struct buffer_head *bh)
{
	lock_buffer(bh);
	if (!buffer_uptodate(bh)) {
		clear_buffer_write_io_error(bh);
		set_buffer_uptodate(bh);
	}
	mark_buffer_dirty(bh);
	unlock_buffer(bh);
}

static struct buffer_head *map_buffer(struct buffer_head **map, u32 n)
{
	return map[n / TINYFS_BITS_PER_BLOCK];
}

/* First clear bit in [start, end), or @end. */
static u32 find_clear(struct buffer_head **map, u32 start, u32 end)
{
	while (start < end) {
		u32 base = round_down(start, TINYFS_BITS_PER_BLOCK);
		u32 size = min(end - base, TINYFS_BITS_PER_BLOCK);
		u32 bit = find_next_zero_bit_le(map_buffer(map, start)->b_data, size, start - base);

		if (bit < size)
			return base + bit;
		start = base + size;
	}
	return end;
}

static struct buffer_head **load_map(struct super_block *sb, u32 start, u32 nblocks)
{
	struct buffer_head **map = kvzalloc_objs(*map, nblocks);
	u32 i;

	if (!map)
		return ERR_PTR(-ENOMEM);
	for (i = 0; i < nblocks; i++) {
		map[i] = sb_bread(sb, start + i);
		if (!map[i]) {
			while (i--)
				brelse(map[i]);
			kvfree(map);
			return ERR_PTR(-EIO);
		}
	}
	return map;
}

static void release_map(struct buffer_head **map, u32 nblocks)
{
	u32 i;

	for (i = 0; i < nblocks; i++)
		brelse(map[i]);
	kvfree(map);
}

/*
 * Read both bitmaps. The bits of reserved numbers and the padding after the last valid
 * bit must be set: the allocator can then never return one of them.
 */
int tinyfs_load_bitmaps(struct super_block *sb)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	struct tinyfs_layout *l = &sbi->s_layout;
	u32 inode_bits = l->inode_bitmap_blocks * TINYFS_BITS_PER_BLOCK;
	u32 block_bits = l->block_bitmap_blocks * TINYFS_BITS_PER_BLOCK;
	u32 i;

	sbi->s_inode_map = load_map(sb, l->inode_bitmap, l->inode_bitmap_blocks);
	if (IS_ERR(sbi->s_inode_map))
		return PTR_ERR(sbi->s_inode_map);
	sbi->s_block_map = load_map(sb, l->block_bitmap, l->block_bitmap_blocks);
	if (IS_ERR(sbi->s_block_map)) {
		release_map(sbi->s_inode_map, l->inode_bitmap_blocks);
		return PTR_ERR(sbi->s_block_map);
	}
	if (find_clear(sbi->s_inode_map, 0, TINYFS_ROOT_INO + 1) != TINYFS_ROOT_INO + 1 ||
	    find_clear(sbi->s_inode_map, sbi->s_inodes_count, inode_bits) != inode_bits ||
	    find_clear(sbi->s_block_map, 0, l->data_start) != l->data_start ||
	    find_clear(sbi->s_block_map, sbi->s_blocks_count, block_bits) != block_bits) {
		pr_err("tinyfs (%s): a reserved bit of a bitmap is clear\n", sb->s_id);
		tinyfs_release_bitmaps(sb);
		return -EFSCORRUPTED;
	}

	/* Count: the counters of the super block are hints, and never trusted. */
	sbi->s_free_inodes = inode_bits;
	for (i = 0; i < l->inode_bitmap_blocks; i++)
		sbi->s_free_inodes -= memweight(sbi->s_inode_map[i]->b_data, TINYFS_BLOCK_SIZE);
	sbi->s_free_blocks = block_bits;
	for (i = 0; i < l->block_bitmap_blocks; i++)
		sbi->s_free_blocks -= memweight(sbi->s_block_map[i]->b_data, TINYFS_BLOCK_SIZE);
	sbi->s_next_inode = TINYFS_ROOT_INO;
	sbi->s_next_block = l->data_start;
	return 0;
}

void tinyfs_release_bitmaps(struct super_block *sb)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);

	release_map(sbi->s_inode_map, sbi->s_layout.inode_bitmap_blocks);
	release_map(sbi->s_block_map, sbi->s_layout.block_bitmap_blocks);
}

static int sync_map(struct buffer_head **map, u32 nblocks)
{
	int err = 0;
	u32 i;

	for (i = 0; i < nblocks; i++)
		if (buffer_dirty(map[i]))
			write_dirty_buffer(map[i], REQ_SYNC);
	for (i = 0; i < nblocks; i++) {
		wait_on_buffer(map[i]);
		if (buffer_write_io_error(map[i]))
			err = -EIO;
	}
	return err;
}

/* For fsync(): start all the writes, then wait. No lock: the buffer lock orders them. */
int tinyfs_sync_bitmaps(struct super_block *sb)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	int err = sync_map(sbi->s_inode_map, sbi->s_layout.inode_bitmap_blocks);
	int err2 = sync_map(sbi->s_block_map, sbi->s_layout.block_bitmap_blocks);

	return err ? err : err2;
}

/* ---- inode numbers ---------------------------------------------------------------- */

bool tinyfs_inode_in_use(struct super_block *sb, u32 ino)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);

	return test_bit_le(ino % TINYFS_BITS_PER_BLOCK, map_buffer(sbi->s_inode_map, ino)->b_data);
}

int tinyfs_alloc_inode_number(struct super_block *sb, u32 *ino)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	struct buffer_head *bh;
	u32 n;

	mutex_lock(&sbi->s_alloc_lock);
	n = find_clear(sbi->s_inode_map, sbi->s_next_inode, sbi->s_inodes_count);
	if (n == sbi->s_inodes_count) {
		mutex_unlock(&sbi->s_alloc_lock);
		return -ENOSPC;
	}
	bh = map_buffer(sbi->s_inode_map, n);
	__set_bit_le(n % TINYFS_BITS_PER_BLOCK, bh->b_data);
	tinyfs_mark_pinned_dirty(bh);
	sbi->s_free_inodes--;
	sbi->s_next_inode = n;
	mutex_unlock(&sbi->s_alloc_lock);
	*ino = n;
	return 0;
}

void tinyfs_free_inode_number(struct super_block *sb, u32 ino)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	struct buffer_head *bh = map_buffer(sbi->s_inode_map, ino);
	bool was_set;

	mutex_lock(&sbi->s_alloc_lock);
	was_set = __test_and_clear_bit_le(ino % TINYFS_BITS_PER_BLOCK, bh->b_data);
	if (was_set) {
		tinyfs_mark_pinned_dirty(bh);
		sbi->s_free_inodes++;
		sbi->s_next_inode = min(sbi->s_next_inode, ino);
	}
	mutex_unlock(&sbi->s_alloc_lock);
	if (!was_set)
		tinyfs_error(sb, "inode %u is already free", ino);
}

/* ---- blocks ----------------------------------------------------------------------- */

/* The caller has checked that the range is in the data area. */
bool tinyfs_blocks_in_use(struct super_block *sb, u32 block, u32 len)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	bool used;

	mutex_lock(&sbi->s_alloc_lock);
	used = find_clear(sbi->s_block_map, block, block + len) == block + len;
	mutex_unlock(&sbi->s_alloc_lock);
	return used;
}

/*
 * First aligned chunk of @size free blocks, or s_blocks_count. @size is a power of two and
 * divides the number of bits of a bitmap block, so a chunk never crosses two of them.
 */
static u32 find_chunk(struct tinyfs_sb_info *sbi, u32 size)
{
	u32 n = round_up(sbi->s_layout.data_start, size);

	for (; n + size <= sbi->s_blocks_count; n += size) {
		const void *map = map_buffer(sbi->s_block_map, n)->b_data;
		u32 bit = n % TINYFS_BITS_PER_BLOCK;

		if (find_next_bit_le(map, bit + size, bit) >= bit + size)
			return n;
	}
	return sbi->s_blocks_count;
}

/*
 * Allocate 1 to @max consecutive blocks, at @goal if it is free. Otherwise prefer the start
 * of a free chunk of @room blocks: a file that grows slowly must not get one extent for
 * each block, because an inode has only 16 extents.
 */
int tinyfs_alloc_blocks(struct super_block *sb, u32 goal, u32 room, u32 max, u32 *block,
			u32 *len)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	struct buffer_head **map = sbi->s_block_map, *bh;
	u32 end = sbi->s_blocks_count, first, n = 0, bit;

	mutex_lock(&sbi->s_alloc_lock);
	if (goal < sbi->s_layout.data_start || goal >= end ||
	    find_clear(map, goal, goal + 1) != goal)
		goal = end;
	for (; goal == end && room >= 8; room /= 2)
		goal = find_chunk(sbi, room);
	if (goal == end)
		goal = find_clear(map, sbi->s_next_block, end);
	if (goal == end)
		goal = find_clear(map, sbi->s_layout.data_start, end);
	if (goal == end) {
		mutex_unlock(&sbi->s_alloc_lock);
		return -ENOSPC;
	}
	first = goal;
	/* Stay in one bitmap block: one buffer to change and to mark dirty. */
	bh = map_buffer(map, first);
	bit = first % TINYFS_BITS_PER_BLOCK;
	do {
		__set_bit_le(bit + n, bh->b_data);
		n++;
	} while (n < max && bit + n < TINYFS_BITS_PER_BLOCK && !test_bit_le(bit + n, bh->b_data));
	tinyfs_mark_pinned_dirty(bh);
	sbi->s_free_blocks -= n;
	if (first == sbi->s_next_block)
		sbi->s_next_block = first + n < end ? first + n : sbi->s_layout.data_start;
	mutex_unlock(&sbi->s_alloc_lock);
	*block = first;
	*len = n;
	return 0;
}

void __tinyfs_free_blocks(struct super_block *sb, u32 block, u32 len)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);

	lockdep_assert_held(&sbi->s_alloc_lock);
	sbi->s_next_block = min(sbi->s_next_block, block);
	while (len) {
		struct buffer_head *bh = map_buffer(sbi->s_block_map, block);
		u32 bit = block % TINYFS_BITS_PER_BLOCK;
		u32 n = min(len, TINYFS_BITS_PER_BLOCK - bit), i;

		for (i = 0; i < n; i++) {
			if (__test_and_clear_bit_le(bit + i, bh->b_data))
				sbi->s_free_blocks++;
			else			/* two files share a block: crafted image */
				tinyfs_error(sb, "block %u is already free", block + i);
		}
		tinyfs_mark_pinned_dirty(bh);
		block += n;
		len -= n;
	}
}

void tinyfs_free_blocks(struct super_block *sb, u32 block, u32 len)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);

	mutex_lock(&sbi->s_alloc_lock);
	__tinyfs_free_blocks(sb, block, len);
	mutex_unlock(&sbi->s_alloc_lock);
}
