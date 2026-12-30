// SPDX-License-Identifier: GPL-2.0-only
/*
 * reclog.c - append small records to a log: the program to optimize in lab 13.
 *
 *   reclog FILE RECORDS       write RECORDS records of 128 bytes
 *
 * It does the obvious thing: one write() and one fdatasync() for each record.
 * Your task: add the options of the README. Measure after each one.
 */
#include <err.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RECORD 128

int main(int argc, char **argv)
{
	char record[RECORD];
	long i, records;
	int fd;

	if (argc != 3)
		errx(2, "usage: reclog FILE RECORDS");
	records = atol(argv[2]);
	fd = open(argv[1], O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		err(1, "%s", argv[1]);

	for (i = 0; i < records; i++) {
		memset(record, '.', RECORD);
		record[snprintf(record, RECORD, "record %ld", i)] = ' ';
		record[RECORD - 1] = '\n';
		if (write(fd, record, RECORD) != RECORD)
			err(1, "write");
		if (fdatasync(fd))
			err(1, "fdatasync");
	}
	return close(fd) ? 1 : 0;
}
