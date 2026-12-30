// SPDX-License-Identifier: GPL-2.0-only
/*
 * disk.c - tinyfs on its image: super block, bitmaps, extents, directories.
 *
 * What it teaches: the algorithms of a simple disk filesystem, without any kernel
 * interface. The metadata areas are mapped in memory, so an inode or a bitmap is
 * changed in place, and the page cache of the image writes it back; fsync() on the image
 * makes everything durable. Data blocks are read and written with pread() and pwrite().
 */
#define _GNU_SOURCE
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "tinyfs.h"

#define TFS_MAX_ROOM	4096		/* blocks: 16 MiB */
#define BLOCK_POS(b)	((uint64_t)(b) << TINYFS_BLOCK_BITS)

int tfs_pread(struct tfs *fs, void *buf, size_t len, uint64_t pos)
{
	ssize_t n = pread(fs->fd, buf, len, pos);

	return n == (ssize_t)len ? 0 : n < 0 ? -errno : -EIO;
}

int tfs_pwrite(struct tfs *fs, const void *buf, size_t len, uint64_t pos)
{
	ssize_t n = pwrite(fs->fd, buf, len, pos);

	return n == (ssize_t)len ? 0 : n < 0 ? -errno : -EIO;
}

int tfs_zero(struct tfs *fs, uint64_t pos, size_t len)
{
	static const uint8_t zeros[TINYFS_BLOCK_SIZE];

	return len ? tfs_pwrite(fs, zeros, len, pos) : 0;
}

/* The caller holds the lock for writing, or runs before the first request. */
void tfs_corrupt(struct tfs *fs, uint32_t ino, const char *why)
{
	fprintf(stderr, "tinyfs: corrupted image, inode %u: %s\n", ino, why);
	if (!fs->ro)
		fs->sb->s_state |= htole16(TINYFS_STATE_ERROR);
}

/* ---- bitmaps ---------------------------------------------------------------------- */

static bool test_bit(const uint8_t *map, uint32_t n)
{
	return map[n / 8] >> (n % 8) & 1;
}

static void set_bits(uint8_t *map, uint32_t n, uint32_t len, bool value)
{
	for (; len; n++, len--) {
		if (value)
			map[n / 8] |= 1U << (n % 8);
		else
			map[n / 8] &= ~(1U << (n % 8));
	}
}

/* First clear bit at or after @start, then from 0; UINT32_MAX when there is none. */
static uint32_t find_clear(const uint8_t *map, uint32_t start, uint32_t end)
{
	for (int pass = 0; pass < 2; pass++) {
		for (uint32_t n = pass ? 0 : start; n < end; n++) {
			if (n % 8 == 0 && map[n / 8] == 0xff)
				n += 7;
			else if (!test_bit(map, n))
				return n;
		}
	}
	return UINT32_MAX;
}

static uint32_t count_clear(const uint8_t *map, uint32_t end)
{
	uint32_t n, clear = 0;

	for (n = 0; n + 8 <= end; n += 8)
		clear += 8 - __builtin_popcount(map[n / 8]);
	for (; n < end; n++)
		clear += !test_bit(map, n);
	return clear;
}

/* ---- super block ------------------------------------------------------------------ */

static const char *check_super(const struct tinyfs_super_block *sb, uint64_t dev_size,
			       struct tinyfs_layout *l)
{
	uint32_t blocks = le32toh(sb->s_blocks_count), inodes = le32toh(sb->s_inodes_count);

	if (le32toh(sb->s_magic) != TINYFS_MAGIC)
		return "no tinyfs super block";
	if (le16toh(sb->s_version) != TINYFS_VERSION)
		return "unknown version";
	if (le32toh(sb->s_block_size) != TINYFS_BLOCK_SIZE)
		return "unsupported block size";
	if (blocks < TINYFS_MIN_BLOCKS || blocks > TINYFS_MAX_BLOCKS ||
	    inodes < TINYFS_MIN_INODES || inodes > TINYFS_MAX_INODES)
		return "block or inode count out of range";
	if (BLOCK_POS(blocks) > dev_size)
		return "the filesystem is larger than the device";
	tinyfs_compute_layout(blocks, inodes, l);
	if (le32toh(sb->s_inode_bitmap) != l->inode_bitmap ||
	    le32toh(sb->s_block_bitmap) != l->block_bitmap ||
	    le32toh(sb->s_inode_table) != l->inode_table ||
	    le32toh(sb->s_data_start) != l->data_start || l->data_start >= blocks)
		return "invalid layout";
	return NULL;
}

int tfs_open(struct tfs *fs, const char *path, bool ro)
{
	struct tinyfs_super_block sb;
	struct tinyfs_inode *root;
	const char *why;
	uint64_t size;
	struct stat st;
	int err;

	memset(fs, 0, sizeof(*fs));
	fs->ro = ro;
	if (stat(path, &st))
		return -errno;
	/* O_EXCL on a block device: refuse a device that the kernel has mounted. */
	fs->fd = open(path, (ro ? O_RDONLY : O_RDWR) | O_CLOEXEC | (S_ISBLK(st.st_mode) ? O_EXCL : 0));
	if (fs->fd < 0)
		return -errno;
	if (flock(fs->fd, (ro ? LOCK_SH : LOCK_EX) | LOCK_NB))
		goto fail_errno;
	if (fstat(fs->fd, &st))
		goto fail_errno;
	size = st.st_size;
	if (S_ISBLK(st.st_mode) && ioctl(fs->fd, BLKGETSIZE64, &size))
		goto fail_errno;
	err = tfs_pread(fs, &sb, sizeof(sb), 0);
	if (err)
		goto fail;
	err = -EINVAL;
	why = check_super(&sb, size, &fs->l);
	if (why) {
		fprintf(stderr, "tinyfs: %s: %s\n", path, why);
		goto fail;
	}
	fs->blocks = le32toh(sb.s_blocks_count);
	fs->inodes = le32toh(sb.s_inodes_count);
	fs->meta = mmap(NULL, BLOCK_POS(fs->l.data_start), PROT_READ | (ro ? 0 : PROT_WRITE),
			MAP_SHARED, fs->fd, 0);
	if (fs->meta == MAP_FAILED)
		goto fail_errno;
	fs->sb = (void *)fs->meta;
	fs->inode_map = fs->meta + BLOCK_POS(fs->l.inode_bitmap);
	fs->block_map = fs->meta + BLOCK_POS(fs->l.block_bitmap);
	fs->table = (void *)(fs->meta + BLOCK_POS(fs->l.inode_table));
	fs->next_block = fs->l.data_start;
	fs->next_inode = TINYFS_ROOT_INO;
	/* Reserved numbers must be marked used, or they could be allocated. */
	if (find_clear(fs->inode_map, 0, TINYFS_ROOT_INO + 1) != UINT32_MAX ||
	    find_clear(fs->block_map, 0, fs->l.data_start) != UINT32_MAX) {
		fprintf(stderr, "tinyfs: %s: a reserved bit of a bitmap is clear\n", path);
		err = -EUCLEAN;
		goto fail_unmap;
	}
	/* Never trust the counters: count. */
	fs->free_blocks = count_clear(fs->block_map, fs->blocks);
	fs->free_inodes = count_clear(fs->inode_map, fs->inodes);

	err = tfs_iget(fs, TINYFS_ROOT_INO, &root);
	if (!err && !S_ISDIR(le16toh(root->i_mode)))
		err = -EUCLEAN;
	if (err)
		goto fail_unmap;
	if (!(le16toh(fs->sb->s_state) & TINYFS_STATE_CLEAN))
		fprintf(stderr, "tinyfs: %s was not unmounted cleanly, run tinyfsck.py\n", path);
	if (!ro) {
		fs->sb->s_state &= ~htole16(TINYFS_STATE_CLEAN);
		fs->sb->s_mount_count = htole32(le32toh(fs->sb->s_mount_count) + 1);
		if (fdatasync(fs->fd)) {
			err = -errno;
			goto fail_unmap;
		}
	}
	return 0;

fail_unmap:
	munmap(fs->meta, BLOCK_POS(fs->l.data_start));
	goto fail;
fail_errno:
	err = -errno;
fail:
	close(fs->fd);
	return err;
}

void tfs_close(struct tfs *fs)
{
	if (!fs->ro) {
		fs->sb->s_free_blocks = htole32(fs->free_blocks);
		fs->sb->s_free_inodes = htole32(fs->free_inodes);
		fs->sb->s_write_time = htole64(time(NULL));
		/* The clean flag must not reach the disk before what it describes. */
		if (fsync(fs->fd) == 0) {
			fs->sb->s_state |= htole16(TINYFS_STATE_CLEAN);
			fsync(fs->fd);
		}
	}
	munmap(fs->meta, BLOCK_POS(fs->l.data_start));
	close(fs->fd);
}

/* ---- inodes ----------------------------------------------------------------------- */

/* Check every field of an inode before it is used. */
static const char *check_inode(struct tfs *fs, const struct tinyfs_inode *inode)
{
	uint16_t mode = le16toh(inode->i_mode), count = le16toh(inode->i_extent_count);
	uint64_t size = le64toh(inode->i_size), end = 0, last, mapped = 0;

	if (!S_ISREG(mode) && !S_ISDIR(mode) && !S_ISLNK(mode))
		return "invalid mode";
	if (le32toh(inode->i_atime_nsec) > 999999999 || le32toh(inode->i_mtime_nsec) > 999999999 ||
	    le32toh(inode->i_ctime_nsec) > 999999999)
		return "invalid time";
	if (count > TINYFS_EXTENTS)
		return "too many extents";
	if (size > TINYFS_MAX_SIZE)
		return "invalid size";
	last = (size + TINYFS_BLOCK_SIZE - 1) >> TINYFS_BLOCK_BITS;
	for (int i = 0; i < count; i++) {
		uint64_t log = le32toh(inode->i_extent[i].e_logical);
		uint64_t phys = le32toh(inode->i_extent[i].e_physical);
		uint64_t len = le32toh(inode->i_extent[i].e_len);

		if (!len || log < end || log + len > last)
			return "invalid logical range";
		if (phys < fs->l.data_start || phys + len > fs->blocks)
			return "extent outside the data area";
		for (uint64_t b = phys; b < phys + len; b++)
			if (!test_bit(fs->block_map, b))
				return "extent over free blocks";
		end = log + len;
		mapped += len;
	}
	if (S_ISDIR(mode) && (size & (TINYFS_BLOCK_SIZE - 1) || mapped != last))
		return "invalid directory size";
	if (S_ISLNK(mode) && (!size || size > TINYFS_SYMLINK_MAX || mapped != 1))
		return "invalid symbolic link";
	return NULL;
}

int tfs_iget(struct tfs *fs, uint32_t ino, struct tinyfs_inode **out)
{
	const char *why;

	if (ino < TINYFS_ROOT_INO || ino >= fs->inodes || !test_bit(fs->inode_map, ino))
		return -EUCLEAN;
	why = check_inode(fs, &fs->table[ino]);
	if (why) {
		fprintf(stderr, "tinyfs: corrupted image, inode %u: %s\n", ino, why);
		return -EUCLEAN;
	}
	*out = &fs->table[ino];
	return 0;
}

void tfs_touch(struct tinyfs_inode *inode, bool mtime)
{
	struct timespec now;

	clock_gettime(CLOCK_REALTIME, &now);
	inode->i_ctime = htole64(now.tv_sec);
	inode->i_ctime_nsec = htole32(now.tv_nsec);
	if (mtime) {
		inode->i_mtime = inode->i_ctime;
		inode->i_mtime_nsec = inode->i_ctime_nsec;
	}
}

int tfs_new_inode(struct tfs *fs, struct tinyfs_inode *dir, mode_t mode, uid_t uid, gid_t gid,
		  uint32_t *out)
{
	uint32_t ino = find_clear(fs->inode_map, fs->next_inode, fs->inodes);
	struct tinyfs_inode *inode;
	uint32_t generation;

	if (ino == UINT32_MAX)
		return -ENOSPC;
	if (le16toh(dir->i_mode) & S_ISGID) {	/* what inode_init_owner() does in the kernel */
		gid = le32toh(dir->i_gid);
		if (S_ISDIR(mode))
			mode |= S_ISGID;
	}
	set_bits(fs->inode_map, ino, 1, true);
	fs->free_inodes--;
	fs->next_inode = ino;
	inode = &fs->table[ino];
	generation = le32toh(inode->i_generation) + 1;
	memset(inode, 0, sizeof(*inode));
	inode->i_mode = htole16(mode);
	inode->i_nlink = htole32(S_ISDIR(mode) ? 2 : 1);
	inode->i_uid = htole32(uid);
	inode->i_gid = htole32(gid);
	inode->i_generation = htole32(generation);
	tfs_touch(inode, true);
	inode->i_atime = inode->i_ctime;
	inode->i_atime_nsec = inode->i_ctime_nsec;
	*out = ino;
	return 0;
}

/* The last name and the last kernel reference are gone. */
void tfs_free_inode(struct tfs *fs, uint32_t ino)
{
	tfs_truncate(fs, &fs->table[ino], 0);
	set_bits(fs->inode_map, ino, 1, false);
	fs->free_inodes++;
	if (ino < fs->next_inode)
		fs->next_inode = ino;
}

/* ---- extents ---------------------------------------------------------------------- */

static void get_extent(const struct tinyfs_inode *inode, int i, uint32_t *log, uint32_t *phys,
		       uint32_t *len)
{
	*log = le32toh(inode->i_extent[i].e_logical);
	*phys = le32toh(inode->i_extent[i].e_physical);
	*len = le32toh(inode->i_extent[i].e_len);
}

static void free_blocks(struct tfs *fs, uint32_t phys, uint32_t len)
{
	set_bits(fs->block_map, phys, len, false);
	fs->free_blocks += len;
	if (phys < fs->next_block)
		fs->next_block = phys;
}

/* First aligned chunk of @size free blocks; @size is a power of two, at least 8. */
static uint32_t find_chunk(struct tfs *fs, uint32_t size)
{
	static const uint8_t clear[TFS_MAX_ROOM / 8];

	for (uint32_t n = (fs->l.data_start + size - 1) / size * size; n + size <= fs->blocks; n += size)
		if (!memcmp(fs->block_map + n / 8, clear, size / 8))
			return n;
	return UINT32_MAX;
}

/*
 * Allocate up to @max consecutive blocks, at @goal if possible. Otherwise prefer the start
 * of a free chunk of @room blocks: a file that grows slowly must not get one extent for
 * each block, because an inode has only 16 extents.
 */
static int alloc_blocks(struct tfs *fs, uint32_t goal, uint32_t room, uint32_t max,
			struct tfs_run *run)
{
	uint32_t n = UINT32_MAX, len = 1;

	if (goal >= fs->l.data_start && goal < fs->blocks && !test_bit(fs->block_map, goal))
		n = goal;
	for (; n == UINT32_MAX && room >= 8; room /= 2)
		n = find_chunk(fs, room);
	if (n == UINT32_MAX)
		n = find_clear(fs->block_map, fs->next_block, fs->blocks);
	if (n == UINT32_MAX)
		return -ENOSPC;
	while (len < max && n + len < fs->blocks && !test_bit(fs->block_map, n + len))
		len++;
	set_bits(fs->block_map, n, len, true);
	fs->free_blocks -= len;
	if (n == fs->next_block)
		fs->next_block = n + len < fs->blocks ? n + len : fs->l.data_start;
	*run = (struct tfs_run){ .phys = n, .len = len, .fresh = true };
	return 0;
}

struct tfs_run tfs_map(const struct tinyfs_inode *inode, uint32_t lblk, uint32_t max)
{
	int count = le16toh(inode->i_extent_count);
	struct tfs_run run = { .len = max };

	for (int i = 0; i < count; i++) {
		uint32_t log, phys, len;

		get_extent(inode, i, &log, &phys, &len);
		if (lblk < log) {		/* hole before this extent */
			if (log - lblk < max)
				run.len = log - lblk;
			break;
		}
		if (lblk - log < len) {
			run.phys = phys + (lblk - log);
			if (len - (lblk - log) < max)
				run.len = len - (lblk - log);
			break;
		}
	}
	return run;
}

/* Like tfs_map(), but fill the hole. The new extent is merged with its neighbors. */
int tfs_map_create(struct tfs *fs, struct tinyfs_inode *inode, uint32_t lblk, uint32_t max,
		   struct tfs_run *run)
{
	struct tinyfs_extent *e = inode->i_extent;
	int count = le16toh(inode->i_extent_count), i, err;
	uint32_t log = 0, phys = 0, len = 0, goal = 0, room;
	bool prev = false, next = false;

	*run = tfs_map(inode, lblk, max);
	if (run->phys)
		return 0;
	for (i = 0; i < count && le32toh(e[i].e_logical) < lblk; i++)
		;				/* the new extent goes to position i */
	if (i > 0) {
		/* Leave room for the hole: when it is filled later, the extents can merge. */
		get_extent(inode, i - 1, &log, &phys, &len);
		goal = (uint64_t)phys + (lblk - log) < fs->blocks ? phys + (lblk - log) : 0;
	}
	/* The more extents the file has, the more room the next one gets. */
	room = count ? 8U << count : 0;
	err = alloc_blocks(fs, goal, room < TFS_MAX_ROOM ? room : TFS_MAX_ROOM, run->len, run);
	if (err)
		return err;
	if (i > 0)
		prev = log + len == lblk && phys + len == run->phys;
	if (i < count)
		next = le32toh(e[i].e_logical) == lblk + run->len &&
		       le32toh(e[i].e_physical) == run->phys + run->len;
	if (prev) {
		len += run->len;
		if (next) {
			len += le32toh(e[i].e_len);
			memmove(&e[i], &e[i + 1], (count - i - 1) * sizeof(*e));
			memset(&e[--count], 0, sizeof(*e));
		}
		e[i - 1].e_len = htole32(len);
	} else if (next) {
		e[i].e_logical = htole32(lblk);
		e[i].e_physical = htole32(run->phys);
		e[i].e_len = htole32(le32toh(e[i].e_len) + run->len);
	} else if (count < TINYFS_EXTENTS) {
		memmove(&e[i + 1], &e[i], (count - i) * sizeof(*e));
		e[i] = (struct tinyfs_extent){ htole32(lblk), htole32(run->phys), htole32(run->len) };
		count++;
	} else {
		free_blocks(fs, run->phys, run->len);
		return -EFBIG;
	}
	inode->i_extent_count = htole16(count);
	return 0;
}

/* Free the blocks at and after logical block @first. */
static void free_extents(struct tfs *fs, struct tinyfs_inode *inode, uint32_t first)
{
	int count = le16toh(inode->i_extent_count);

	while (count > 0) {
		uint32_t log, phys, len, keep;

		get_extent(inode, count - 1, &log, &phys, &len);
		if (log + len <= first)
			break;
		keep = log < first ? first - log : 0;
		free_blocks(fs, phys + keep, len - keep);
		if (keep) {
			inode->i_extent[count - 1].e_len = htole32(keep);
			break;
		}
		memset(&inode->i_extent[--count], 0, sizeof(struct tinyfs_extent));
	}
	inode->i_extent_count = htole16(count);
}

int tfs_truncate(struct tfs *fs, struct tinyfs_inode *inode, uint64_t size)
{
	uint64_t old = le64toh(inode->i_size);
	uint32_t tail = size & (TINYFS_BLOCK_SIZE - 1);

	if (size > TINYFS_MAX_SIZE)
		return -EFBIG;
	if (size < old && tail) {
		/* Keep the rule: bytes after the end of the file are zero. */
		struct tfs_run run = tfs_map(inode, size >> TINYFS_BLOCK_BITS, 1);
		int err = run.phys ? tfs_zero(fs, BLOCK_POS(run.phys) + tail,
					      TINYFS_BLOCK_SIZE - tail) : 0;
		if (err)
			return err;
	}
	if (size < old)
		free_extents(fs, inode, (size + TINYFS_BLOCK_SIZE - 1) >> TINYFS_BLOCK_BITS);
	inode->i_size = htole64(size);
	return 0;
}

uint32_t tfs_inode_blocks(const struct tinyfs_inode *inode)
{
	uint32_t total = 0;

	for (int i = 0; i < le16toh(inode->i_extent_count); i++)
		total += le32toh(inode->i_extent[i].e_len);
	return total;
}

/* ---- directories ------------------------------------------------------------------ */

static uint64_t slot_pos(const struct tinyfs_inode *dir, uint32_t slot)
{
	struct tfs_run run = tfs_map(dir, slot / TINYFS_DIRENTS_PER_BLOCK, 1);

	return BLOCK_POS(run.phys) + slot % TINYFS_DIRENTS_PER_BLOCK * TINYFS_DIRENT_SIZE;
}

static uint32_t dir_slots(const struct tinyfs_inode *dir)
{
	return le64toh(dir->i_size) / TINYFS_DIRENT_SIZE;
}

/* Returns 1 when the slot holds a valid entry, 0 when it is free, -ENOENT at the end. */
int tfs_dir_read(struct tfs *fs, struct tinyfs_inode *dir, uint32_t slot, struct tinyfs_dirent *de)
{
	uint32_t ino;
	int err;

	if (slot >= dir_slots(dir))
		return -ENOENT;
	err = tfs_pread(fs, de, sizeof(*de), slot_pos(dir, slot));
	if (err)
		return err;
	ino = le32toh(de->d_ino);
	if (!ino)
		return 0;
	if (ino >= fs->inodes || !de->d_name_len || de->d_name_len > TINYFS_NAME_LEN ||
	    memchr(de->d_name, '/', de->d_name_len) || memchr(de->d_name, 0, de->d_name_len)) {
		fprintf(stderr, "tinyfs: corrupted directory entry %u\n", slot);
		return -EUCLEAN;
	}
	return 1;
}

int tfs_dir_find(struct tfs *fs, struct tinyfs_inode *dir, const char *name, uint32_t *slot,
		 uint32_t *ino)
{
	size_t len = strlen(name);
	struct tinyfs_dirent de;
	int ret;

	if (len > TINYFS_NAME_LEN)
		return -ENAMETOOLONG;
	for (uint32_t s = 0; ; s++) {
		ret = tfs_dir_read(fs, dir, s, &de);
		if (ret < 0)
			return ret;
		if (ret && de.d_name_len == len && !memcmp(de.d_name, name, len)) {
			*slot = s;
			*ino = le32toh(de.d_ino);
			return 0;
		}
	}
}

static uint8_t mode_to_type(mode_t mode)
{
	return S_ISDIR(mode) ? TINYFS_FT_DIR : S_ISLNK(mode) ? TINYFS_FT_LNK : TINYFS_FT_REG;
}

int tfs_dir_add(struct tfs *fs, struct tinyfs_inode *dir, const char *name, uint32_t ino, mode_t mode)
{
	uint32_t slot, slots = dir_slots(dir);
	struct tinyfs_dirent de;
	size_t len = strlen(name);
	int ret;

	if (len > TINYFS_NAME_LEN)
		return -ENAMETOOLONG;
	for (slot = 0; slot < slots; slot++) {
		ret = tfs_dir_read(fs, dir, slot, &de);
		if (ret < 0)
			return ret;
		if (!ret)
			break;
	}
	if (slot == slots) {			/* full: add one block, zeroed before it is visible */
		struct tfs_run run;

		ret = tfs_map_create(fs, dir, slot / TINYFS_DIRENTS_PER_BLOCK, 1, &run);
		if (ret)
			return ret;
		ret = tfs_zero(fs, BLOCK_POS(run.phys), TINYFS_BLOCK_SIZE);
		if (ret) {
			free_extents(fs, dir, slot / TINYFS_DIRENTS_PER_BLOCK);
			return ret;
		}
		dir->i_size = htole64(le64toh(dir->i_size) + TINYFS_BLOCK_SIZE);
	}
	memset(&de, 0, sizeof(de));
	de.d_ino = htole32(ino);
	de.d_name_len = len;
	de.d_type = mode_to_type(mode);
	memcpy(de.d_name, name, len);
	ret = tfs_pwrite(fs, &de, sizeof(de), slot_pos(dir, slot));
	if (!ret)
		tfs_touch(dir, true);
	return ret;
}

/* Point an existing entry to another inode, or free the slot when @ino is 0. */
int tfs_dir_set(struct tfs *fs, struct tinyfs_inode *dir, uint32_t slot, uint32_t ino, mode_t mode)
{
	struct tinyfs_dirent de;
	int ret = tfs_dir_read(fs, dir, slot, &de);

	if (ret < 0)
		return ret;
	if (!ino)
		memset(&de, 0, sizeof(de));
	else
		de.d_type = mode_to_type(mode);
	de.d_ino = htole32(ino);
	ret = tfs_pwrite(fs, &de, sizeof(de), slot_pos(dir, slot));
	if (!ret)
		tfs_touch(dir, true);
	return ret;
}

/* Returns 1 when the directory is empty. */
int tfs_dir_empty(struct tfs *fs, struct tinyfs_inode *dir)
{
	struct tinyfs_dirent de;

	for (uint32_t slot = 0; ; slot++) {
		int ret = tfs_dir_read(fs, dir, slot, &de);

		if (ret)
			return ret == -ENOENT ? 1 : ret < 0 ? ret : 0;
	}
}
