// SPDX-License-Identifier: BSD-3-Clause
/*
 * mkfs.tinyfs - create an empty tinyfs on a block device or in a file.
 *
 *   mkfs.tinyfs [-N inodes] [-L label] [-U uuid] [-s size[K|M|G]] [-q] TARGET
 *
 * What it teaches: a filesystem is only a data structure. mkfs writes five areas and
 * makes them consistent; no kernel code is involved.
 */
#define _GNU_SOURCE
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "tinyfs_format.h"

static void die(const char *what)
{
	fprintf(stderr, "mkfs.tinyfs: %s: %s\n", what, strerror(errno));
	exit(1);
}

static void refuse(const char *why)
{
	fprintf(stderr, "mkfs.tinyfs: %s\n", why);
	exit(1);
}

static void write_block(int fd, uint32_t block, const void *buf)
{
	ssize_t n = pwrite(fd, buf, TINYFS_BLOCK_SIZE, (off_t)block << TINYFS_BLOCK_BITS);

	if (n != TINYFS_BLOCK_SIZE) {
		if (n >= 0)
			errno = EIO;
		die("write");
	}
}

/* Write a bitmap: bits below @used are set, and so are bits from @valid onwards. */
static void write_bitmap(int fd, uint32_t start, uint32_t nblocks, uint64_t used, uint64_t valid)
{
	static uint8_t buf[TINYFS_BLOCK_SIZE];

	for (uint32_t b = 0; b < nblocks; b++) {
		uint64_t base = (uint64_t)b * TINYFS_BITS_PER_BLOCK;

		memset(buf, 0, sizeof(buf));
		for (uint32_t i = 0; i < TINYFS_BITS_PER_BLOCK; i++)
			if (base + i < used || base + i >= valid)
				buf[i / 8] |= 1U << (i % 8);
		write_block(fd, start + b, buf);
	}
}

static uint64_t parse_number(const char *s)
{
	char *end;
	unsigned long long v;

	errno = 0;
	v = strtoull(s, &end, 0);
	if (errno || end == s)
		refuse("invalid number");
	switch (*end) {
	case 'G': case 'g': v <<= 10; /* fall through */
	case 'M': case 'm': v <<= 10; /* fall through */
	case 'K': case 'k': v <<= 10; end++;
	}
	if (*end)
		refuse("invalid number");
	return v;
}

static void parse_uuid(const char *s, uint8_t uuid[16])
{
	int n = 0;

	for (; *s && n < 32; s++) {
		int c = *s, v;

		if (c == '-')
			continue;
		if (c >= '0' && c <= '9')
			v = c - '0';
		else if ((c | 32) >= 'a' && (c | 32) <= 'f')
			v = (c | 32) - 'a' + 10;
		else
			refuse("invalid UUID");
		uuid[n / 2] = (uint8_t)(uuid[n / 2] << 4 | v);
		n++;
	}
	if (n != 32 || *s)
		refuse("invalid UUID");
}

int main(int argc, char **argv)
{
	static uint8_t block[TINYFS_BLOCK_SIZE];
	struct tinyfs_super_block *sb = (void *)block;
	struct tinyfs_inode *inode = (void *)block;
	struct tinyfs_layout l;
	uint64_t size = 0, blocks, inodes = 0;
	uint8_t uuid[16] = { 0 };
	const char *label = "";
	int opt, fd, quiet = 0, have_uuid = 0;
	struct timespec now;
	struct stat st;

	while ((opt = getopt(argc, argv, "N:L:U:s:q")) != -1) {
		switch (opt) {
		case 'N': inodes = parse_number(optarg); break;
		case 'L': label = optarg; break;
		case 'U': parse_uuid(optarg, uuid); have_uuid = 1; break;
		case 's': size = parse_number(optarg); break;
		case 'q': quiet = 1; break;
		default: goto usage;
		}
	}
	if (optind != argc - 1)
		goto usage;
	if (strlen(label) > sizeof(sb->s_label))
		refuse("the label is longer than 16 bytes");

	/* O_EXCL on a block device fails when the device is mounted or otherwise claimed. */
	fd = open(argv[optind], O_RDWR | O_CLOEXEC);
	if (fd < 0 && errno == ENOENT && size)
		fd = open(argv[optind], O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
	if (fd < 0 || fstat(fd, &st))
		die(argv[optind]);
	if (S_ISBLK(st.st_mode)) {
		uint64_t dev_size;
		int excl = open(argv[optind], O_RDWR | O_EXCL | O_CLOEXEC);

		if (excl < 0)
			die(argv[optind]);
		close(fd);
		fd = excl;
		if (ioctl(fd, BLKGETSIZE64, &dev_size))
			die("BLKGETSIZE64");
		if (size > dev_size)
			refuse("the size is larger than the device");
		if (!size)
			size = dev_size;
	} else if (S_ISREG(st.st_mode)) {
		if (!size)
			size = st.st_size;
		else if (ftruncate(fd, size))
			die("ftruncate");
	} else {
		refuse("the target is neither a file nor a block device");
	}

	blocks = size >> TINYFS_BLOCK_BITS;
	if (blocks > TINYFS_MAX_BLOCKS)
		blocks = TINYFS_MAX_BLOCKS;
	if (!inodes)				/* one inode for each 16 KiB */
		inodes = blocks / 4;
	inodes = (inodes + TINYFS_INODES_PER_BLOCK - 1) / TINYFS_INODES_PER_BLOCK
		 * TINYFS_INODES_PER_BLOCK;	/* fill the last table block */
	if (inodes < TINYFS_MIN_INODES)
		inodes = TINYFS_MIN_INODES;
	if (inodes > TINYFS_MAX_INODES)
		refuse("too many inodes");
	if (blocks < TINYFS_MIN_BLOCKS)
		refuse("the target is smaller than 64 KiB");
	tinyfs_compute_layout(blocks, inodes, &l);
	if (l.data_start >= blocks)
		refuse("no space is left for data: use fewer inodes");
	if (!have_uuid) {
		if (getrandom(uuid, sizeof(uuid), 0) != sizeof(uuid))
			die("getrandom");
		uuid[6] = (uuid[6] & 0x0f) | 0x40;	/* version 4 */
		uuid[8] = (uuid[8] & 0x3f) | 0x80;	/* RFC 9562 variant */
	}
	clock_gettime(CLOCK_REALTIME, &now);

	/* The super block goes last: an interrupted mkfs leaves no valid filesystem. */
	write_block(fd, 0, block);
	write_bitmap(fd, l.inode_bitmap, l.inode_bitmap_blocks, TINYFS_ROOT_INO + 1, inodes);
	write_bitmap(fd, l.block_bitmap, l.block_bitmap_blocks, l.data_start, blocks);
	for (uint32_t b = 1; b < l.inode_table_blocks; b++)
		write_block(fd, l.inode_table + b, block);

	/* Root directory: empty, so it has no data block. */
	inode += TINYFS_ROOT_INO;
	inode->i_mode = htole16(S_IFDIR | 0755);
	inode->i_nlink = htole32(2);
	inode->i_uid = htole32(getuid());
	inode->i_gid = htole32(getgid());
	inode->i_atime = inode->i_mtime = inode->i_ctime = htole64(now.tv_sec);
	inode->i_atime_nsec = inode->i_mtime_nsec = inode->i_ctime_nsec = htole32(now.tv_nsec);
	write_block(fd, l.inode_table, block);
	if (fsync(fd))
		die("fsync");

	memset(block, 0, sizeof(block));
	sb->s_magic = htole32(TINYFS_MAGIC);
	sb->s_version = htole16(TINYFS_VERSION);
	sb->s_state = htole16(TINYFS_STATE_CLEAN);
	sb->s_block_size = htole32(TINYFS_BLOCK_SIZE);
	sb->s_blocks_count = htole32(blocks);
	sb->s_inodes_count = htole32(inodes);
	sb->s_free_blocks = htole32(blocks - l.data_start);
	sb->s_free_inodes = htole32(inodes - TINYFS_ROOT_INO - 1);
	sb->s_inode_bitmap = htole32(l.inode_bitmap);
	sb->s_block_bitmap = htole32(l.block_bitmap);
	sb->s_inode_table = htole32(l.inode_table);
	sb->s_data_start = htole32(l.data_start);
	sb->s_write_time = htole64(now.tv_sec);
	memcpy(sb->s_uuid, uuid, sizeof(uuid));
	memcpy(sb->s_label, label, strlen(label));
	write_block(fd, 0, block);
	if (fsync(fd) || close(fd))
		die("fsync");

	if (!quiet)
		printf("%s: %u blocks of 4 KiB, %u inodes\n"
		       "inode bitmap at %u, block bitmap at %u, inode table at %u, data at %u\n",
		       argv[optind], (unsigned int)blocks, (unsigned int)inodes,
		       l.inode_bitmap, l.block_bitmap, l.inode_table, l.data_start);
	return 0;
usage:
	fprintf(stderr, "usage: mkfs.tinyfs [-N inodes] [-L label] [-U uuid] [-s size[K|M|G]] [-q] TARGET\n");
	return 2;
}
