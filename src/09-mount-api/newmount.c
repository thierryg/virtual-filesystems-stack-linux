// SPDX-License-Identifier: GPL-2.0-only
/*
 * newmount - mount a filesystem with the file-descriptor API, one step at a time.
 *
 *   newmount [-v] [-t TYPE] [-o OPT[,OPT...]] [-a ATTR[,ATTR...]] [-xbn] SOURCE TARGET
 *   newmount [-v] -R [-o OPT[,OPT...]] TARGET        reconfigure the superblock
 *
 *   -o   options of the superblock, each one sent with its own fsconfig() call
 *   -a   attributes of the mount: ro nosuid nodev noexec noatime nodiratime
 *        strictatime nosymfollow
 *   -x   fail instead of reusing an existing superblock (FSCONFIG_CMD_CREATE_EXCL)
 *   -b   mount beneath the top mount of TARGET (MOVE_MOUNT_BENEATH)
 *   -n   stop before move_mount(): nothing becomes visible
 *   -v   print every system call
 *
 * What it teaches: creating a superblock, creating a mount, and attaching that mount
 * are three separate steps, and the driver explains a failure in words. Each read()
 * of the context descriptor returns one message: "e ..." error, "w ..." warning,
 * "i ..." information.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mount-uapi.h"

static int verbose;

/* Print and consume the messages queued in the filesystem context. */
static void drain_log(int fsfd)
{
	char msg[4096];
	ssize_t n;

	/* ENODATA means that the queue is empty; it keeps the 8 newest messages. */
	while ((n = read(fsfd, msg, sizeof(msg) - 1)) > 0) {
		msg[n] = '\0';
		fprintf(stderr, "  kernel: %s%s", msg, msg[n - 1] == '\n' ? "" : "\n");
	}
}

static void check(int fsfd, long ret, const char *call)
{
	int err = errno;

	if (verbose || ret < 0)
		fprintf(stderr, "%s = %ld%s%s\n", call, ret, ret < 0 ? " " : "",
			ret < 0 ? strerror(err) : "");
	if (fsfd >= 0)
		drain_log(fsfd);
	if (ret < 0)
		exit(1);
}

static void set_option(int fsfd, const char *key, const char *value)
{
	char call[512];
	int ret;

	if (value) {
		ret = sys_fsconfig(fsfd, FSCONFIG_SET_STRING, key, value, 0);
		snprintf(call, sizeof(call), "fsconfig(SET_STRING, \"%s\", \"%s\")", key, value);
	} else {
		ret = sys_fsconfig(fsfd, FSCONFIG_SET_FLAG, key, NULL, 0);
		snprintf(call, sizeof(call), "fsconfig(SET_FLAG, \"%s\")", key);
	}
	check(fsfd, ret, call);
}

static void set_options(int fsfd, char *list)
{
	char *opt;

	while ((opt = strsep(&list, ","))) {
		char *value = strchr(opt, '=');

		if (!*opt)
			continue;
		if (value)
			*value++ = '\0';
		set_option(fsfd, opt, value);
	}
}

static unsigned int parse_attrs(char *list)
{
	static const struct { const char *name; unsigned int flag; } table[] = {
		{ "ro", MOUNT_ATTR_RDONLY }, { "nosuid", MOUNT_ATTR_NOSUID },
		{ "nodev", MOUNT_ATTR_NODEV }, { "noexec", MOUNT_ATTR_NOEXEC },
		{ "noatime", MOUNT_ATTR_NOATIME }, { "nodiratime", MOUNT_ATTR_NODIRATIME },
		{ "strictatime", MOUNT_ATTR_STRICTATIME },
		{ "nosymfollow", MOUNT_ATTR_NOSYMFOLLOW },
	};
	unsigned int attrs = 0;
	char *name;

	while ((name = strsep(&list, ","))) {
		size_t i;

		for (i = 0; i < sizeof(table) / sizeof(table[0]); i++)
			if (!strcmp(name, table[i].name))
				break;
		if (i == sizeof(table) / sizeof(table[0])) {
			fprintf(stderr, "newmount: unknown attribute '%s'\n", name);
			exit(2);
		}
		attrs |= table[i].flag;
	}
	return attrs;
}

static void usage(void)
{
	fputs("usage: newmount [-v] [-t TYPE] [-o OPTS] [-a ATTRS] [-xbn] SOURCE TARGET\n"
	      "       newmount [-v] -R [-o OPTS] TARGET\n", stderr);
	exit(2);
}

int main(int argc, char **argv)
{
	unsigned int attrs = 0, create = FSCONFIG_CMD_CREATE, beneath = 0;
	int reconfigure = 0, dry_run = 0, fsfd, mntfd, opt;
	const char *type = "ext4";
	char *options = NULL;

	while ((opt = getopt(argc, argv, "t:o:a:xbnRv")) != -1) {
		switch (opt) {
		case 't': type = optarg; break;
		case 'o': options = optarg; break;
		case 'a': attrs = parse_attrs(optarg); break;
		case 'x': create = FSCONFIG_CMD_CREATE_EXCL; break;
		case 'b': beneath = MOVE_MOUNT_BENEATH; break;
		case 'n': dry_run = 1; break;
		case 'R': reconfigure = 1; break;
		case 'v': verbose = 1; break;
		default: usage();
		}
	}
	if (argc - optind != (reconfigure ? 1 : 2))
		usage();

	if (reconfigure) {
		fsfd = sys_fspick(AT_FDCWD, argv[optind], FSPICK_CLOEXEC);
		check(fsfd, fsfd, "fspick()");
		set_options(fsfd, options);
		check(fsfd, sys_fsconfig(fsfd, FSCONFIG_CMD_RECONFIGURE, NULL, NULL, 0),
		      "fsconfig(CMD_RECONFIGURE)");
		return 0;
	}

	/* 1. A context: finds the filesystem type, loads its module if needed. */
	fsfd = sys_fsopen(type, FSOPEN_CLOEXEC);
	check(fsfd, fsfd, "fsopen()");

	/* 2. Parameters, one per call: the driver can refuse each one by name. */
	set_option(fsfd, "source", argv[optind]);
	set_options(fsfd, options);

	/* 3. The superblock: this is where the driver reads the device. */
	check(fsfd, sys_fsconfig(fsfd, create, NULL, NULL, 0),
	      create == FSCONFIG_CMD_CREATE ? "fsconfig(CMD_CREATE)" :
					      "fsconfig(CMD_CREATE_EXCL)");

	/* 4. A mount of that superblock, attached to nothing. */
	mntfd = sys_fsmount(fsfd, FSMOUNT_CLOEXEC, attrs);
	check(fsfd, mntfd, "fsmount()");
	if (dry_run) {
		puts("detached mount created, then dropped");
		return 0;
	}

	/* 5. The only step that changes the mount namespace. */
	check(fsfd, sys_move_mount(mntfd, "", AT_FDCWD, argv[optind + 1],
				   MOVE_MOUNT_F_EMPTY_PATH | beneath),
	      beneath ? "move_mount(BENEATH)" : "move_mount()");
	return 0;
}
