// SPDX-License-Identifier: GPL-2.0-only
/*
 * mntwatch - report mount changes, with the old and the new kernel interface.
 *
 *   mntwatch poll SECONDS       poll() on /proc/self/mountinfo
 *   mntwatch fanotify SECONDS   fanotify mount events (Linux 6.15 and later)
 *
 * What it teaches: poll() only says that something changed since the last call, so
 * the caller must read the whole table again. fanotify queues one event per mount,
 * with the unique ID that statmount() takes.
 */
#include <errno.h>
#include <inttypes.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/fanotify.h>
#include "mount-uapi.h"

/* From include/uapi/linux/fanotify.h of 7.4, absent from older headers */
#ifndef FAN_REPORT_MNT
#define FAN_REPORT_MNT 0x00004000
#define FAN_MNT_ATTACH 0x01000000
#define FAN_MNT_DETACH 0x02000000
#define FAN_MARK_MNTNS 0x00000110
#define FAN_EVENT_INFO_TYPE_MNT 7
#endif

struct mnt_event_info {
	struct fanotify_event_info_header hdr;
	uint64_t mnt_id;
};

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static int remaining_ms(const struct timespec *end)
{
	struct timespec now;
	long ms;

	clock_gettime(CLOCK_MONOTONIC, &now);
	ms = (end->tv_sec - now.tv_sec) * 1000 + (end->tv_nsec - now.tv_nsec) / 1000000;
	return ms > 0 ? ms : 0;
}

/* The file must be read to its end: each open file remembers the last event seen. */
static int count_lines(int fd)
{
	char buf[4096];
	int lines = 0;
	ssize_t n;

	lseek(fd, 0, SEEK_SET);
	while ((n = read(fd, buf, sizeof(buf))) > 0)
		for (ssize_t i = 0; i < n; i++)
			lines += buf[i] == '\n';
	return lines;
}

static void watch_poll(const struct timespec *end)
{
	struct pollfd p = { .events = POLLPRI };

	p.fd = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
	if (p.fd < 0)
		die("/proc/self/mountinfo");
	printf("start: %d mounts\n", count_lines(p.fd));
	fflush(stdout);
	while (poll(&p, 1, remaining_ms(end)) > 0) {
		printf("changed (%s%s): %d mounts\n", p.revents & POLLPRI ? "POLLPRI" : "",
		       p.revents & POLLERR ? " POLLERR" : "", count_lines(p.fd));
		fflush(stdout);
	}
}

static void print_event(const struct fanotify_event_metadata *ev)
{
	const struct mnt_event_info *info = (const void *)((const char *)ev + ev->metadata_len);
	int attach = !!(ev->mask & FAN_MNT_ATTACH), detach = !!(ev->mask & FAN_MNT_DETACH);
	struct id_req req = {
		.size = sizeof(req), .param = STATMOUNT_MNT_POINT | STATMOUNT_FS_TYPE,
	};
	union {
		struct mnt_stat s;
		char space[8192];
	} buf;

	if (ev->event_len <= ev->metadata_len || info->hdr.info_type != FAN_EVENT_INFO_TYPE_MNT) {
		printf("event without mount information, mask %#" PRIx64 "\n",
		       (uint64_t)ev->mask);
		return;
	}
	printf("%s mount %" PRIu64, attach && detach ? "move  " : attach ? "attach" : "detach",
	       info->mnt_id);
	req.mnt_id = info->mnt_id;
	if (!sys_statmount(&req, &buf.s, sizeof(buf), 0) && (buf.s.mask & STATMOUNT_MNT_POINT))
		printf(" %s on %s", buf.s.str + buf.s.fs_type, buf.s.str + buf.s.mnt_point);
	putchar('\n');
}

static void watch_fanotify(const struct timespec *end)
{
	_Alignas(struct fanotify_event_metadata) char buf[4096];
	struct pollfd p = { .events = POLLIN };

	p.fd = fanotify_init(FAN_CLASS_NOTIF | FAN_CLOEXEC | FAN_REPORT_MNT, O_RDONLY);
	if (p.fd < 0)
		die("fanotify_init(FAN_REPORT_MNT)");
	/* The mark is on a mount namespace, given by its nsfs file. */
	if (fanotify_mark(p.fd, FAN_MARK_ADD | FAN_MARK_MNTNS, FAN_MNT_ATTACH | FAN_MNT_DETACH,
			  AT_FDCWD, "/proc/self/ns/mnt"))
		die("fanotify_mark(FAN_MARK_MNTNS)");
	puts("start");
	fflush(stdout);
	while (poll(&p, 1, remaining_ms(end)) > 0) {
		ssize_t n = read(p.fd, buf, sizeof(buf));
		struct fanotify_event_metadata *ev = (void *)buf;

		if (n < 0)
			die("read");
		for (; FAN_EVENT_OK(ev, n); ev = FAN_EVENT_NEXT(ev, n))
			print_event(ev);
		fflush(stdout);
	}
}

int main(int argc, char **argv)
{
	struct timespec end;

	if (argc != 3 || (strcmp(argv[1], "poll") && strcmp(argv[1], "fanotify"))) {
		fputs("usage: mntwatch poll|fanotify SECONDS\n", stderr);
		return 2;
	}
	clock_gettime(CLOCK_MONOTONIC, &end);
	end.tv_sec += atoi(argv[2]);
	if (argv[1][0] == 'p')
		watch_poll(&end);
	else
		watch_fanotify(&end);
	return 0;
}
