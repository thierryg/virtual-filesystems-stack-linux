// SPDX-License-Identifier: BSD-3-Clause
/*
 * durable.c - replace the content of a file so that a power loss leaves the old or the new
 * version, never a mix and never an empty file.
 *
 * Teaches: write to a temporary file, fsync() it, rename() it, fsync() the directory.
 *
 *   durable DIR NAME TEXT
 */
#define _GNU_SOURCE
#include <err.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void replace(int dir, const char *name, const char *text)
{
	char tmp[256];
	size_t len = strlen(text), done = 0;
	int fd;

	/*
	 * TODO: this version truncates the file in place. After a power loss the file can be
	 * empty. Write to a temporary name, then make the data, the rename, and the directory
	 * entry durable, in the right order.
	 */
	(void)tmp;
	fd = openat(dir, name, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0644);
	if (fd < 0)
		err(1, "%s", name);
	while (done < len) {
		ssize_t n = write(fd, text + done, len - done);

		if (n < 0)
			err(1, "write");
		done += n;
	}
	if (close(fd))
		err(1, "close");
}

int main(int argc, char **argv)
{
	int dir;

	if (argc != 4)
		errx(2, "usage: durable DIR NAME TEXT");
	dir = open(argv[1], O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dir < 0)
		err(1, "%s", argv[1]);
	replace(dir, argv[2], argv[3]);
	close(dir);
	return 0;
}
