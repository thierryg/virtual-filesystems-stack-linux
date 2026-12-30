// SPDX-License-Identifier: BSD-3-Clause
/*
 * hellofs - the smallest useful filesystem on the high-level libfuse API.
 *
 * It teaches four callbacks (getattr, readdir, open, read), option parsing with
 * fuse_opt, and what fuse_main() does. The tree is one read-only file:
 *
 *	/hello		"Hello, <who>!\n"
 *
 *	./hellofs -o who=VFS /mnt
 *	cat /mnt/hello
 *	fusermount3 -u /mnt
 *
 * src/06-hellofs-kernel shows the same tree from a kernel module.
 */
#define FUSE_USE_VERSION 317

#include <errno.h>
#include <fuse.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct hello_options {
	char *who;
	int help;
} options;

static char text[128];
static size_t text_len;

static const struct fuse_opt option_spec[] = {
	{ "who=%s", offsetof(struct hello_options, who), 1 },
	{ "-h", offsetof(struct hello_options, help), 1 },
	{ "--help", offsetof(struct hello_options, help), 1 },
	FUSE_OPT_END
};

static int hello_getattr(const char *path, struct stat *st, struct fuse_file_info *fi)
{
	(void)fi;
	if (!strcmp(path, "/")) {
		st->st_mode = S_IFDIR | 0755;
		st->st_nlink = 2;
		return 0;
	}
	if (!strcmp(path, "/hello")) {
		st->st_mode = S_IFREG | 0444;
		st->st_nlink = 1;
		st->st_size = text_len;
		return 0;
	}
	return -ENOENT;
}

static int hello_readdir(const char *path, void *buf, fuse_fill_dir_t fill, off_t off,
			 struct fuse_file_info *fi, enum fuse_readdir_flags flags)
{
	(void)off;
	(void)fi;
	(void)flags;
	if (strcmp(path, "/"))
		return -ENOENT;
	fill(buf, ".", NULL, 0, FUSE_FILL_DIR_DEFAULTS);
	fill(buf, "..", NULL, 0, FUSE_FILL_DIR_DEFAULTS);
	fill(buf, "hello", NULL, 0, FUSE_FILL_DIR_DEFAULTS);
	return 0;
}

static int hello_open(const char *path, struct fuse_file_info *fi)
{
	if (strcmp(path, "/hello"))
		return -ENOENT;
	if ((fi->flags & O_ACCMODE) != O_RDONLY)
		return -EACCES;
	fi->keep_cache = 1;	/* the text never changes: keep the page cache */
	return 0;
}

static int hello_read(const char *path, char *buf, size_t size, off_t off,
		      struct fuse_file_info *fi)
{
	(void)path;
	(void)fi;
	if ((size_t)off >= text_len)
		return 0;		/* end of file */
	if (size > text_len - off)
		size = text_len - off;
	memcpy(buf, text + off, size);
	return size;
}

static const struct fuse_operations hello_ops = {
	.getattr = hello_getattr,
	.readdir = hello_readdir,
	.open = hello_open,
	.read = hello_read,
};

int main(int argc, char *argv[])
{
	struct fuse_args args = FUSE_ARGS_INIT(argc, argv);
	int ret;

	options.who = strdup("VFS");	/* fuse_opt_parse() frees and replaces it */
	if (!options.who || fuse_opt_parse(&args, &options, option_spec, NULL) == -1)
		return 1;
	if (options.help) {
		printf("usage: %s [options] <mountpoint>\n\n    -o who=NAME            name to greet (VFS)\n\n",
		       argv[0]);
		if (fuse_opt_add_arg(&args, "--help"))
			return 1;
		args.argv[0][0] = '\0';	/* fuse_main() then skips its usage line */
	}
	text_len = snprintf(text, sizeof(text), "Hello, %s!\n", options.who);
	if (text_len >= sizeof(text)) {
		fprintf(stderr, "hellofs: name too long\n");
		return 1;
	}
	ret = fuse_main(args.argc, args.argv, &hello_ops, NULL);
	fuse_opt_free_args(&args);
	free(options.who);
	return ret;
}
