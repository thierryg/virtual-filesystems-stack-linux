// SPDX-License-Identifier: GPL-2.0-only
/*
 * lsmnt - list mounts with listmount() and statmount(), without parsing /proc.
 *
 *   lsmnt             one line per mount: unique ID, parent, type, source, target
 *   lsmnt -i          the format of /proc/self/mountinfo, rebuilt from statmount()
 *   lsmnt -q          quoted fields, for the comparison of lab 12
 *   lsmnt -N NSFILE   another mount namespace, such as /proc/PID/ns/mnt
 *   lsmnt -s          print the mask of the fields that this kernel supports
 *
 * What it teaches: IDs that are never reused, a request mask as in statx(), strings
 * returned as offsets, and the two loops that a correct caller needs: restart
 * listmount() after the last ID, and grow the buffer on EOVERFLOW.
 */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mount-uapi.h"

#define WANTED (STATMOUNT_SB_BASIC | STATMOUNT_MNT_BASIC | STATMOUNT_PROPAGATE_FROM | \
		STATMOUNT_MNT_ROOT | STATMOUNT_MNT_POINT | STATMOUNT_FS_TYPE | \
		STATMOUNT_MNT_OPTS | STATMOUNT_FS_SUBTYPE | STATMOUNT_SB_SOURCE)

static int nsfd;		/* 0: the caller's namespace, as the kernel defines it */

/* statmount() one mount; NULL when it disappeared since listmount(). */
static struct mnt_stat *stat_mount(uint64_t id, uint64_t mask)
{
	static struct mnt_stat *buf;
	static size_t size = 1024;
	struct id_req req = {
		.size = sizeof(req), .fd = nsfd, .mnt_id = id, .param = mask,
	};

	for (; (buf = realloc(buf, size)); size *= 2) {
		if (!sys_statmount(&req, buf, size, 0))
			return buf;
		if (errno == ENOENT)
			return NULL;
		if (errno != EOVERFLOW)
			break;
	}
	perror("statmount");
	exit(1);
}

/* A string field, or "" when the kernel did not set its bit. */
static const char *field(const struct mnt_stat *s, uint64_t bit, uint32_t offset)
{
	return s->mask & bit ? s->str + offset : "";
}

/* Escape like the kernel: every character of 'set' becomes a backslash and octal. */
static void put_escaped(const char *s, const char *set)
{
	for (; *s; s++) {
		if (strchr(set, *s))
			printf("\\%03o", (unsigned char)*s);
		else
			putchar(*s);
	}
}

static void put_type(const struct mnt_stat *s, const char *set)
{
	put_escaped(field(s, STATMOUNT_FS_TYPE, s->fs_type), set);
	if (s->mask & STATMOUNT_FS_SUBTYPE) {
		putchar('.');
		put_escaped(s->str + s->fs_subtype, set);
	}
}

/* Same order as show_mountinfo() in fs/proc_namespace.c. */
static void print_mountinfo(const struct mnt_stat *s)
{
	static const struct { uint64_t flag; const char *name; } attrs[] = {
		{ MOUNT_ATTR_NOSUID, ",nosuid" }, { MOUNT_ATTR_NODEV, ",nodev" },
		{ MOUNT_ATTR_NOEXEC, ",noexec" }, { MOUNT_ATTR_NOATIME, ",noatime" },
		{ MOUNT_ATTR_NODIRATIME, ",nodiratime" },
	}, sb_flags[] = {
		{ MS_SYNCHRONOUS, ",sync" }, { MS_DIRSYNC, ",dirsync" },
		{ MS_LAZYTIME, ",lazytime" },
	};
	const char *opts = field(s, STATMOUNT_MNT_OPTS, s->mnt_opts);
	size_t i;

	printf("%u %u %u:%u ", s->mnt_id_old, s->mnt_parent_id_old,
	       s->sb_dev_major, s->sb_dev_minor);
	put_escaped(field(s, STATMOUNT_MNT_ROOT, s->mnt_root), " \t\n\\");
	putchar(' ');
	put_escaped(field(s, STATMOUNT_MNT_POINT, s->mnt_point), " \t\n\\");
	fputs(s->mnt_attr & MOUNT_ATTR_RDONLY ? " ro" : " rw", stdout);
	for (i = 0; i < sizeof(attrs) / sizeof(attrs[0]); i++)
		if (s->mnt_attr & attrs[i].flag)
			fputs(attrs[i].name, stdout);
	/* relatime is the value 0 of a 3-bit field, not a flag */
	if ((s->mnt_attr & MOUNT_ATTR__ATIME) == MOUNT_ATTR_RELATIME)
		fputs(",relatime", stdout);
	if (s->mnt_attr & MOUNT_ATTR_NOSYMFOLLOW)
		fputs(",nosymfollow", stdout);
	if (s->mnt_attr & MOUNT_ATTR_IDMAP)
		fputs(",idmapped", stdout);

	if (s->mnt_propagation & MS_SHARED)
		printf(" shared:%" PRIu64, s->mnt_peer_group);
	if (s->mnt_propagation & MS_SLAVE) {
		printf(" master:%" PRIu64, s->mnt_master);
		if (s->propagate_from && s->propagate_from != s->mnt_master)
			printf(" propagate_from:%" PRIu64, s->propagate_from);
	}
	if (s->mnt_propagation & MS_UNBINDABLE)
		fputs(" unbindable", stdout);

	fputs(" - ", stdout);
	put_type(s, " \t\n\\#");
	putchar(' ');
	put_escaped(field(s, STATMOUNT_SB_SOURCE, s->sb_source), " \t\n\\#");
	fputs(s->sb_flags & MS_RDONLY ? " ro" : " rw", stdout);
	for (i = 0; i < sizeof(sb_flags) / sizeof(sb_flags[0]); i++)
		if (s->sb_flags & sb_flags[i].flag)
			fputs(sb_flags[i].name, stdout);
	printf("%s%s\n", *opts ? "," : "", opts);
}

static void put_quoted(const char *s)
{
	putchar('"');
	put_escaped(s, "\"\\\n\t");
	putchar('"');
}

static void print_quoted(const struct mnt_stat *s)
{
	printf("%u %u %u:%u ", s->mnt_id_old, s->mnt_parent_id_old,
	       s->sb_dev_major, s->sb_dev_minor);
	put_type(s, "");
	putchar(' ');
	put_quoted(field(s, STATMOUNT_SB_SOURCE, s->sb_source));
	putchar(' ');
	put_quoted(field(s, STATMOUNT_MNT_ROOT, s->mnt_root));
	putchar(' ');
	put_quoted(field(s, STATMOUNT_MNT_POINT, s->mnt_point));
	putchar('\n');
}

static void print_table(const struct mnt_stat *s)
{
	printf("%-11" PRIu64 " %-11" PRIu64 " ", s->mnt_id, s->mnt_parent_id);
	put_type(s, "");
	putchar(' ');
	put_quoted(field(s, STATMOUNT_SB_SOURCE, s->sb_source));
	putchar(' ');
	put_quoted(field(s, STATMOUNT_MNT_POINT, s->mnt_point));
	putchar('\n');
}

int main(int argc, char **argv)
{
	void (*print)(const struct mnt_stat *) = print_table;
	struct id_req req = { .size = sizeof(req), .mnt_id = LSMT_ROOT };
	uint64_t ids[64];
	int opt, show_mask = 0;
	ssize_t n;

	while ((opt = getopt(argc, argv, "iqN:s")) != -1) {
		switch (opt) {
		case 'i': print = print_mountinfo; break;
		case 'q': print = print_quoted; break;
		case 's': show_mask = 1; break;
		case 'N':
			nsfd = open(optarg, O_RDONLY | O_CLOEXEC);
			if (nsfd < 0) {
				perror(optarg);
				return 1;
			}
			break;
		default:
			fputs("usage: lsmnt [-i | -q | -s] [-N NSFILE]\n", stderr);
			return 2;
		}
	}
	req.fd = nsfd;

	do {
		n = sys_listmount(&req, ids, sizeof(ids) / sizeof(ids[0]), 0);
		if (n < 0) {
			perror("listmount");
			return 1;
		}
		for (ssize_t i = 0; i < n; i++) {
			struct mnt_stat *s;

			if (show_mask) {
				s = stat_mount(ids[i], STATMOUNT_SUPPORTED_MASK);
				if (!s)
					continue;
				printf("supported mask: %#" PRIx64 "\n", s->supported_mask);
				return 0;
			}
			s = stat_mount(ids[i], WANTED);
			if (s)
				print(s);
		}
		if (n > 0)
			req.param = ids[n - 1];	/* continue after the last ID */
	} while (n > 0);
	return 0;
}
