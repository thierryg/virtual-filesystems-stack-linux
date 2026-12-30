// SPDX-License-Identifier: BSD-3-Clause
/*
 * lookup.c - latency of a path lookup with a cold, a warm, and a negative dentry.
 *
 * Teaches: what the dentry cache saves. statx() is used because it does a full path walk
 * and almost nothing else.
 *
 *   lookup DIR      DIR is on a filesystem with a real device; files are created in it
 */
#define _GNU_SOURCE
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FILES 1000

static long long now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int compare(const void *a, const void *b)
{
	const long long x = *(const long long *)a, y = *(const long long *)b;

	return (x > y) - (x < y);
}

/* 1 frees the page cache, 2 frees unused dentries and inodes, 3 does both. */
static void drop_caches(void)
{
	int fd;

	sync();
	fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
	if (fd < 0 || write(fd, "3", 1) != 1)
		err(1, "drop_caches");
	close(fd);
}

/* Look up FILES names once each and print the median and the 99th percentile. */
static void measure(const char *title, int dir, const char *prefix, int expected)
{
	static long long t[FILES];
	struct statx stx;
	char name[64];

	for (int i = 0; i < FILES; i++) {
		int ret;

		snprintf(name, sizeof(name), "%s%d", prefix, i);
		t[i] = now_ns();
		ret = statx(dir, name, 0, STATX_INO, &stx);
		t[i] = now_ns() - t[i];
		if ((ret ? errno : 0) != expected)
			err(1, "%s: unexpected result", name);
	}
	qsort(t, FILES, sizeof(t[0]), compare);
	printf("%-26s %10lld %10lld\n", title, t[FILES / 2], t[FILES * 99 / 100]);
}

int main(int argc, char **argv)
{
	char name[64];
	int dir;

	if (argc != 2)
		errx(2, "usage: lookup DIR");
	dir = open(argv[1], O_RDONLY | O_DIRECTORY);
	if (dir < 0)
		err(1, "%s", argv[1]);
	for (int i = 0; i < FILES; i++) {
		int fd;

		snprintf(name, sizeof(name), "file%d", i);
		fd = openat(dir, name, O_CREAT | O_WRONLY, 0644);
		if (fd < 0)
			err(1, "%s", name);
		close(fd);
	}

	printf("%-26s %10s %10s\n", "nanoseconds", "median", "p99");
	/*
	 * TODO: call measure() four times, each with the caches in the right state:
	 *   "cold, file exists"         the dentry and the inode are not in memory
	 *   "warm, file exists"         both are in memory
	 *   "first miss, no such file"  no dentry yet for this name (expect ENOENT)
	 *   "negative dentry"           the same names again
	 * This first call is measured in the wrong state for its title. Why?
	 */
	(void)drop_caches;
	measure("cold, file exists", dir, "file", 0);
	return 0;
}
