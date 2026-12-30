// SPDX-License-Identifier: BSD-3-Clause
/*
 * poll_ticks FILE COUNT - wait for events with poll(), then read without blocking.
 *
 * It teaches the client side of FUSE poll: the process sleeps in poll(), and wakes up
 * when the server calls fuse_notify_poll(). Exit status 0 when COUNT events arrived.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	struct pollfd pfd = { .events = POLLIN };
	char buf[128];
	int count;

	if (argc != 3 || (count = atoi(argv[2])) <= 0) {
		fprintf(stderr, "usage: %s FILE COUNT\n", argv[0]);
		return 2;
	}
	pfd.fd = open(argv[1], O_RDONLY | O_NONBLOCK);
	if (pfd.fd < 0) {
		perror(argv[1]);
		return 1;
	}
	if (read(pfd.fd, buf, sizeof(buf)) != -1 || errno != EAGAIN) {
		fprintf(stderr, "expected EAGAIN before the first event\n");
		return 1;
	}
	while (count--) {
		ssize_t len;

		if (poll(&pfd, 1, 5000) != 1) {
			fprintf(stderr, "no event in 5 seconds\n");
			return 1;
		}
		len = read(pfd.fd, buf, sizeof(buf));
		if (len < 0) {
			perror("read");
			return 1;
		}
		fwrite(buf, 1, len, stdout);
	}
	return 0;
}
