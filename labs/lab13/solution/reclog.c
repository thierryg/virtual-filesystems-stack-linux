// SPDX-License-Identifier: GPL-2.0-only
/*
 * reclog.c - append small records to a log, with the optimizations of lab 13.
 *
 *   reclog [-b BYTES] [-g RECORDS] [-n] [-p | -z] FILE RECORDS
 *
 *   -b BYTES     collect records in a buffer of BYTES before write()
 *   -g RECORDS   group commit: one fdatasync() for RECORDS records (default 1)
 *   -n           no fdatasync(), except one at the end
 *   -p           reserve the whole file with fallocate()
 *   -z           write zeros over the whole file first, so that a record later
 *                changes only data: no allocation, no new size, no metadata
 *
 * What a crash can lose: the records of the current group (-g), or everything
 * since the last writeback (-n). A record counts as safe only after commit().
 */
#define _GNU_SOURCE
#include <err.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RECORD 128

static int fd;
static char *buffer;
static size_t used, size = RECORD;

static void flush_buffer(void)
{
	size_t done = 0;

	while (done < used) {
		ssize_t n = write(fd, buffer + done, used - done);

		if (n < 0)
			err(1, "write");
		done += n;
	}
	used = 0;
}

/* After this call, every record that was added is on stable storage. */
static void commit(void)
{
	flush_buffer();
	if (fdatasync(fd))
		err(1, "fdatasync");
}

static void add(long number)
{
	char *record = buffer + used;

	memset(record, '.', RECORD);
	record[snprintf(record, RECORD, "record %ld", number)] = ' ';
	record[RECORD - 1] = '\n';
	used += RECORD;
	if (used == size)
		flush_buffer();
}

static void fill_with_zeros(off_t length)
{
	static char zeros[1 << 16];

	for (off_t at = 0; at < length; at += sizeof(zeros)) {
		size_t n = length - at < (off_t)sizeof(zeros) ? length - at : (off_t)sizeof(zeros);

		if (pwrite(fd, zeros, n, at) != (ssize_t)n)
			err(1, "pwrite");
	}
	if (fsync(fd))
		err(1, "fsync");
}

int main(int argc, char **argv)
{
	bool sync = true, reserve = false, zero = false;
	long group = 1, records;
	int opt;

	while ((opt = getopt(argc, argv, "b:g:npz")) != -1) {
		switch (opt) {
		case 'b': size = atol(optarg) / RECORD * RECORD; break;
		case 'g': group = atol(optarg); break;
		case 'n': sync = false; break;
		case 'p': reserve = true; break;
		case 'z': zero = true; break;
		default: return 2;
		}
	}
	if (argc - optind != 2 || size < RECORD || group < 1)
		errx(2, "usage: reclog [-b BYTES] [-g RECORDS] [-n] [-p | -z] FILE RECORDS");
	records = atol(argv[optind + 1]);
	buffer = malloc(size);
	fd = open(argv[optind], O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (!buffer || fd < 0)
		err(1, "%s", argv[optind]);
	if (reserve && fallocate(fd, 0, 0, records * RECORD))
		err(1, "fallocate");
	if (zero)
		fill_with_zeros(records * RECORD);

	for (long i = 0; i < records; i++) {
		add(i);
		if (sync && (i + 1) % group == 0)
			commit();
	}
	commit();
	free(buffer);
	return close(fd) ? 1 : 0;
}
