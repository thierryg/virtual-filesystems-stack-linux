// SPDX-License-Identifier: BSD-3-Clause
/*
 * holder.c - watch the life of an inode after unlink().
 *
 * Teaches: a name (dentry), an open file (struct file) and an inode have separate life
 * cycles. The blocks are freed by the last iput() with i_nlink == 0, not by unlink().
 *
 *   holder DIR [pause]    "pause" waits for a line on stdin before the last close()
 */
#define _GNU_SOURCE
#include <err.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define SIZE (64UL << 20)

static void report(const char *step, const char *dir, int fd)
{
	struct statvfs vfs;
	struct stat st = { .st_nlink = 0 };

	if (statvfs(dir, &vfs))
		err(1, "statvfs");
	if (fd >= 0 && fstat(fd, &st))
		err(1, "fstat");
	printf("%-28s free %6llu MiB", step,
	       (unsigned long long)vfs.f_bfree * vfs.f_frsize >> 20);
	if (fd >= 0)
		printf("   st_nlink %lu, st_size %llu MiB", (unsigned long)st.st_nlink,
		       (unsigned long long)st.st_size >> 20);
	printf("\n");
	fflush(stdout);
}

int main(int argc, char **argv)
{
	static char buf[1 << 20];
	char path[4096], byte;
	int fd, copy;

	if (argc < 2)
		errx(2, "usage: holder DIR [pause]");
	snprintf(path, sizeof(path), "%s/big", argv[1]);
	report("before", argv[1], -1);

	fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd < 0)
		err(1, "%s", path);
	memset(buf, 'x', sizeof(buf));
	for (unsigned long done = 0; done < SIZE; done += sizeof(buf))
		if (write(fd, buf, sizeof(buf)) != sizeof(buf))
			err(1, "write");
	if (fsync(fd))
		err(1, "fsync");
	report("written", argv[1], fd);

	/*
	 * TODO 1: remove the name with unlink(), then call
	 *         report("after unlink()", argv[1], fd). Predict the free space first.
	 */

	/*
	 * TODO 2: make a second descriptor with dup(), store it in "copy", close "fd", and
	 *         call report("after close() of one fd", argv[1], copy).
	 *         Then read the last byte through "copy" with pread().
	 */
	copy = fd;
	(void)byte;

	if (argc > 2) {
		printf("pid %d holds fd %d\n", getpid(), copy);
		fflush(stdout);
		getchar();
	}
	close(copy);			/* last fput(), dput(), iput(): evict() */
	report("after the last close()", argv[1], -1);
	return 0;
}
