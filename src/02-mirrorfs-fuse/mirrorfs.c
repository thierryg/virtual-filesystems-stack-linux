// SPDX-License-Identifier: BSD-3-Clause
/*
 * mirrorfs - a loopback filesystem on the high-level libfuse API.
 *
 * It teaches file handles, read_buf()/write_buf(), the cache options, and what each
 * request costs: every operation is counted and timed.
 *
 *	./mirrorfs -o root=/srv/data /mnt
 *	getfattr --only-values -n user.mirrorfs.stats /mnt	live statistics
 *	setfattr -n user.mirrorfs.reset /mnt			back to zero
 *
 * Options: root=DIR (required), writeback, direct, direct_mmap, keep, timeout=SEC,
 * nosplice, stats=FILE (report written at unmount). See README.md.
 *
 * Not for untrusted users: like every simple loopback, it runs each operation with the
 * credentials of the server. Mount it for one user, or add -o default_permissions.
 */
#define FUSE_USE_VERSION 317
#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fuse.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define XATTR_STATS "user.mirrorfs.stats"
#define XATTR_RESET "user.mirrorfs.reset"

/* ---- per-operation statistics ------------------------------------------------ */

#define OPS(X) X(getattr) X(readlink) X(mknod) X(mkdir) X(unlink) X(rmdir) X(symlink) \
	X(rename) X(link) X(chmod) X(chown) X(truncate) X(utimens) X(open) X(create)  \
	X(read) X(write) X(flush) X(release) X(fsync) X(statfs) X(opendir) X(readdir) \
	X(releasedir) X(fsyncdir) X(fallocate) X(lseek) X(copy_range) X(flock)

#define AS_ENUM(name) OP_##name,
#define AS_NAME(name) #name,
enum op { OPS(AS_ENUM) OP_COUNT };
static const char *const op_name[] = { OPS(AS_NAME) };

static struct op_stat {
	atomic_ulong calls, errors, bytes, ns;
} op_stats[OP_COUNT];

static uint64_t now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

/* Close one measurement and pass the handler's result through. */
static ssize_t op_end(enum op op, uint64_t start, ssize_t ret)
{
	struct op_stat *s = &op_stats[op];

	atomic_fetch_add(&s->calls, 1);
	atomic_fetch_add(&s->ns, now_ns() - start);
	if (ret < 0)
		atomic_fetch_add(&s->errors, 1);
	else if (op == OP_read || op == OP_write || op == OP_copy_range)
		atomic_fetch_add(&s->bytes, ret);
	return ret;
}

/* Time an expression that follows the libc convention: -1 and errno on failure. */
#define TIMED(op, expr) ({						\
	uint64_t start_ = now_ns();					\
	ssize_t ret_ = (expr);						\
	op_end(OP_##op, start_, ret_ == -1 ? -errno : ret_); })

static size_t stats_format(char *buf, size_t size)
{
	size_t len = snprintf(buf, size, "%-11s %9s %7s %12s %9s\n",
			      "operation", "calls", "errors", "bytes", "avg_us");

	for (int i = 0; i < OP_COUNT; i++) {
		unsigned long calls = atomic_load(&op_stats[i].calls);

		if (calls && len < size)
			len += snprintf(buf + len, size - len, "%-11s %9lu %7lu %12lu %9.1f\n",
					op_name[i], calls, atomic_load(&op_stats[i].errors),
					atomic_load(&op_stats[i].bytes),
					atomic_load(&op_stats[i].ns) / 1000.0 / calls);
	}
	return len < size ? len : size - 1;
}

/* ---- options ------------------------------------------------------------------- */

static struct mirror_options {
	char *root, *stats;
	double timeout;
	int writeback, direct, direct_mmap, keep, nosplice, help;
} opt = { .timeout = 1.0 };

static int root_fd = -1;

#define OPT(t, field) { t, offsetof(struct mirror_options, field), 1 }
static const struct fuse_opt option_spec[] = {
	OPT("root=%s", root), OPT("stats=%s", stats), OPT("timeout=%lf", timeout),
	OPT("writeback", writeback), OPT("direct", direct), OPT("direct_mmap", direct_mmap),
	OPT("keep", keep), OPT("nosplice", nosplice), OPT("-h", help), OPT("--help", help),
	FUSE_OPT_END
};

/* FUSE paths start with "/"; the *at() calls want a path relative to root_fd. */
static const char *rel(const char *path)
{
	return path[1] ? path + 1 : ".";
}

/* ---- metadata ---------------------------------------------------------------- */

static int mirror_getattr(const char *path, struct stat *st, struct fuse_file_info *fi)
{
	return TIMED(getattr, fi ? fstat(fi->fh, st) :
		     fstatat(root_fd, rel(path), st, AT_SYMLINK_NOFOLLOW));
}

static int mirror_readlink(const char *path, char *buf, size_t size)
{
	ssize_t len = TIMED(readlink, readlinkat(root_fd, rel(path), buf, size - 1));

	if (len < 0)
		return len;
	buf[len] = '\0';	/* the high-level API wants a string, and returns 0 */
	return 0;
}

/* New objects belong to the caller, not to the server. */
static int give_to_caller(const char *path)
{
	const struct fuse_context *ctx = fuse_get_context();

	if (geteuid() != 0)
		return 0;
	return fchownat(root_fd, rel(path), ctx->uid, ctx->gid, AT_SYMLINK_NOFOLLOW);
}

static int mirror_mknod(const char *path, mode_t mode, dev_t rdev)
{
	return TIMED(mknod, mknodat(root_fd, rel(path), mode, rdev) ?: give_to_caller(path));
}

static int mirror_mkdir(const char *path, mode_t mode)
{
	return TIMED(mkdir, mkdirat(root_fd, rel(path), mode) ?: give_to_caller(path));
}

static int mirror_symlink(const char *target, const char *path)
{
	return TIMED(symlink, symlinkat(target, root_fd, rel(path)) ?: give_to_caller(path));
}

static int mirror_unlink(const char *path)
{
	return TIMED(unlink, unlinkat(root_fd, rel(path), 0));
}

static int mirror_rmdir(const char *path)
{
	return TIMED(rmdir, unlinkat(root_fd, rel(path), AT_REMOVEDIR));
}

static int mirror_rename(const char *from, const char *to, unsigned int flags)
{
	return TIMED(rename, renameat2(root_fd, rel(from), root_fd, rel(to), flags));
}

static int mirror_link(const char *from, const char *to)
{
	return TIMED(link, linkat(root_fd, rel(from), root_fd, rel(to), 0));
}

static int mirror_chmod(const char *path, mode_t mode, struct fuse_file_info *fi)
{
	return TIMED(chmod, fi ? fchmod(fi->fh, mode) : fchmodat(root_fd, rel(path), mode, 0));
}

static int mirror_chown(const char *path, uid_t uid, gid_t gid, struct fuse_file_info *fi)
{
	return TIMED(chown, fi ? fchown(fi->fh, uid, gid) :
		     fchownat(root_fd, rel(path), uid, gid, AT_SYMLINK_NOFOLLOW));
}

static int mirror_utimens(const char *path, const struct timespec tv[2],
			  struct fuse_file_info *fi)
{
	return TIMED(utimens, fi ? futimens(fi->fh, tv) :
		     utimensat(root_fd, rel(path), tv, AT_SYMLINK_NOFOLLOW));
}

static int truncate_path(const char *path, off_t size)
{
	int fd = openat(root_fd, rel(path), O_WRONLY | O_NOFOLLOW | O_CLOEXEC);
	int ret, err;

	if (fd < 0)
		return -1;
	ret = ftruncate(fd, size);
	err = errno;
	close(fd);
	errno = err;
	return ret;
}

static int mirror_truncate(const char *path, off_t size, struct fuse_file_info *fi)
{
	return TIMED(truncate, fi ? ftruncate(fi->fh, size) : truncate_path(path, size));
}

static int mirror_statfs(const char *path, struct statvfs *sv)
{
	(void)path;
	return TIMED(statfs, fstatvfs(root_fd, sv));
}

/* ---- file data ----------------------------------------------------------------- */

/*
 * With the writeback cache the kernel, not the application, decides what is read and
 * written: it reads the rest of a partial page from an O_WRONLY file, and it places
 * appended data itself.
 */
static int server_flags(int flags)
{
	flags &= ~O_NOFOLLOW;
	if (opt.writeback) {
		if ((flags & O_ACCMODE) == O_WRONLY)
			flags = (flags & ~O_ACCMODE) | O_RDWR;
		flags &= ~O_APPEND;
	}
	return (flags & ~O_DIRECT) | O_CLOEXEC;	/* request buffers are not aligned */
}

static int file_ready(struct fuse_file_info *fi, int fd)
{
	fi->fh = fd;
	fi->direct_io = opt.direct;
	fi->keep_cache = opt.keep;
	fi->parallel_direct_writes = opt.direct;	/* the lower filesystem serializes */
	return 0;
}

static int mirror_open(const char *path, struct fuse_file_info *fi)
{
	int fd = TIMED(open, openat(root_fd, rel(path), server_flags(fi->flags)));

	return fd < 0 ? fd : file_ready(fi, fd);
}

static int mirror_create(const char *path, mode_t mode, struct fuse_file_info *fi)
{
	int fd = TIMED(create, openat(root_fd, rel(path), server_flags(fi->flags) | O_CREAT,
				      mode));

	if (fd < 0)
		return fd;
	if (geteuid() == 0) {
		const struct fuse_context *ctx = fuse_get_context();

		if (fchown(fd, ctx->uid, ctx->gid)) {
			int err = errno;

			close(fd);
			return -err;
		}
	}
	return file_ready(fi, fd);
}

/*
 * Describe the data instead of copying it: libfuse then splices from fd to /dev/fuse,
 * or reads into its own buffer. The I/O happens after this handler returns, so the
 * time measured here is only the cost of the description.
 */
static int mirror_read_buf(const char *path, struct fuse_bufvec **bufp, size_t size,
			   off_t off, struct fuse_file_info *fi)
{
	uint64_t start = now_ns();
	struct fuse_bufvec *src = malloc(sizeof(*src));

	(void)path;
	if (!src)
		return op_end(OP_read, start, -ENOMEM);
	*src = FUSE_BUFVEC_INIT(size);
	src->buf[0].flags = FUSE_BUF_IS_FD | FUSE_BUF_FD_SEEK;
	src->buf[0].fd = fi->fh;
	src->buf[0].pos = off;
	*bufp = src;		/* libfuse frees it */
	op_end(OP_read, start, size);
	return 0;
}

/* buf is memory, or a pipe when the kernel data was spliced: the copy handles both. */
static int mirror_write_buf(const char *path, struct fuse_bufvec *buf, off_t off,
			    struct fuse_file_info *fi)
{
	struct fuse_bufvec dst = FUSE_BUFVEC_INIT(fuse_buf_size(buf));
	uint64_t start = now_ns();

	(void)path;
	dst.buf[0].flags = FUSE_BUF_IS_FD | FUSE_BUF_FD_SEEK;
	dst.buf[0].fd = fi->fh;
	dst.buf[0].pos = off;
	return op_end(OP_write, start, fuse_buf_copy(&dst, buf, FUSE_BUF_SPLICE_NONBLOCK));
}

/* Called for each close(): report delayed errors (NFS, quotas) while someone listens. */
static int mirror_flush(const char *path, struct fuse_file_info *fi)
{
	(void)path;
	return TIMED(flush, close(dup(fi->fh)));
}

static int mirror_release(const char *path, struct fuse_file_info *fi)
{
	(void)path;
	TIMED(release, close(fi->fh));
	return 0;		/* nobody receives this error */
}

static int mirror_fsync(const char *path, int datasync, struct fuse_file_info *fi)
{
	(void)path;
	return TIMED(fsync, datasync ? fdatasync(fi->fh) : fsync(fi->fh));
}

static int mirror_fallocate(const char *path, int mode, off_t off, off_t len,
			    struct fuse_file_info *fi)
{
	(void)path;
	return TIMED(fallocate, fallocate(fi->fh, mode, off, len));
}

static off_t mirror_lseek(const char *path, off_t off, int whence, struct fuse_file_info *fi)
{
	(void)path;
	return TIMED(lseek, lseek(fi->fh, off, whence));
}

static ssize_t mirror_copy_range(const char *in, struct fuse_file_info *fi_in, off_t off_in,
				 const char *out, struct fuse_file_info *fi_out,
				 off_t off_out, size_t len, int flags)
{
	(void)in;
	(void)out;
	return TIMED(copy_range, copy_file_range(fi_in->fh, &off_in, fi_out->fh, &off_out,
						 len, flags));
}

static int mirror_flock(const char *path, struct fuse_file_info *fi, int op)
{
	(void)path;
	return TIMED(flock, flock(fi->fh, op));
}

/* ---- directories ---------------------------------------------------------------- */

static DIR *dir_of(struct fuse_file_info *fi)
{
	return (DIR *)(uintptr_t)fi->fh;
}

static int mirror_opendir(const char *path, struct fuse_file_info *fi)
{
	uint64_t start = now_ns();
	int fd = openat(root_fd, rel(path), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	DIR *dir = fd < 0 ? NULL : fdopendir(fd);
	int err = errno;

	if (!dir) {
		if (fd >= 0)
			close(fd);
		return op_end(OP_opendir, start, -err);
	}
	fi->fh = (uintptr_t)dir;
	fi->keep_cache = fi->cache_readdir = opt.keep;
	return op_end(OP_opendir, start, 0);
}

/*
 * Pass the directory offsets of the lower filesystem to fill(): the listing then
 * continues where the previous request stopped, whatever the size of the directory.
 * Two threads can read one handle, and the position is per handle: one lock covers all.
 */
static int mirror_readdir(const char *path, void *buf, fuse_fill_dir_t fill, off_t off,
			  struct fuse_file_info *fi, enum fuse_readdir_flags flags)
{
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	uint64_t start = now_ns();
	DIR *dir = dir_of(fi);
	struct dirent *de;
	int err = 0;

	(void)path;
	pthread_mutex_lock(&lock);
	seekdir(dir, off);
	while (errno = 0, (de = readdir(dir))) {
		struct stat st = { .st_ino = de->d_ino, .st_mode = DTTOIF(de->d_type) };
		enum fuse_fill_dir_flags fill_flags = FUSE_FILL_DIR_DEFAULTS;

		/* READDIRPLUS: the kernel wants the attributes too, and saves LOOKUPs */
		if ((flags & FUSE_READDIR_PLUS) &&
		    !fstatat(dirfd(dir), de->d_name, &st, AT_SYMLINK_NOFOLLOW))
			fill_flags = FUSE_FILL_DIR_PLUS;
		if (fill(buf, de->d_name, &st, telldir(dir), fill_flags))
			break;		/* the buffer is full */
	}
	if (!de)
		err = -errno;
	pthread_mutex_unlock(&lock);
	return op_end(OP_readdir, start, err);
}

static int mirror_releasedir(const char *path, struct fuse_file_info *fi)
{
	(void)path;
	TIMED(releasedir, closedir(dir_of(fi)));
	return 0;
}

static int mirror_fsyncdir(const char *path, int datasync, struct fuse_file_info *fi)
{
	(void)path;
	(void)datasync;
	return TIMED(fsyncdir, fsync(dirfd(dir_of(fi))));
}

/* ---- statistics as extended attributes of the root ---------------------------------- */

static int mirror_getxattr(const char *path, const char *name, char *value, size_t size)
{
	char text[4096];
	size_t len;

	if (strcmp(path, "/") || strcmp(name, XATTR_STATS))
		return -ENODATA;
	len = stats_format(text, sizeof(text));
	if (!size)
		return len + 256;	/* probe: leave room, the numbers grow meanwhile */
	if (size < len)
		return -ERANGE;
	memcpy(value, text, len);
	return len;
}

static int mirror_setxattr(const char *path, const char *name, const char *value,
			   size_t size, int flags)
{
	(void)value;
	(void)size;
	(void)flags;
	if (strcmp(path, "/") || strcmp(name, XATTR_RESET))
		return -EOPNOTSUPP;
	for (int i = 0; i < OP_COUNT; i++) {
		atomic_store(&op_stats[i].calls, 0);
		atomic_store(&op_stats[i].errors, 0);
		atomic_store(&op_stats[i].bytes, 0);
		atomic_store(&op_stats[i].ns, 0);
	}
	return 0;
}

/* ---- start and stop ------------------------------------------------------------------ */

static void want(struct fuse_conn_info *conn, uint64_t cap, const char *name)
{
	if (!fuse_set_feature_flag(conn, cap))
		fuse_log(FUSE_LOG_WARNING, "mirrorfs: the kernel does not offer %s\n", name);
}

static void *mirror_init(struct fuse_conn_info *conn, struct fuse_config *cfg)
{
	if (opt.writeback)
		want(conn, FUSE_CAP_WRITEBACK_CACHE, "WRITEBACK_CACHE");
	if (opt.direct_mmap)
		want(conn, FUSE_CAP_DIRECT_IO_ALLOW_MMAP, "DIRECT_IO_ALLOW_MMAP");
	if (opt.nosplice)
		fuse_unset_feature_flag(conn, FUSE_CAP_SPLICE_READ);
	else
		want(conn, FUSE_CAP_SPLICE_WRITE, "SPLICE_WRITE");
	cfg->use_ino = 1;	/* st_ino of the lower filesystem; nodeids stay libfuse's own */
	cfg->nullpath_ok = 1;	/* handlers with a file handle do not need the path */
	cfg->entry_timeout = cfg->attr_timeout = opt.timeout;
	return NULL;
}

static void mirror_destroy(void *data)
{
	char text[4096];
	size_t len = stats_format(text, sizeof(text));
	FILE *f;

	(void)data;
	if (!opt.stats)
		return;
	umask(022);
	f = fopen(opt.stats, "w");
	if (!f || fwrite(text, 1, len, f) != len)
		fuse_log(FUSE_LOG_ERR, "mirrorfs: cannot write %s\n", opt.stats);
	if (f)
		fclose(f);
}

static const struct fuse_operations mirror_ops = {
	.getattr = mirror_getattr,
	.readlink = mirror_readlink,
	.mknod = mirror_mknod,
	.mkdir = mirror_mkdir,
	.unlink = mirror_unlink,
	.rmdir = mirror_rmdir,
	.symlink = mirror_symlink,
	.rename = mirror_rename,
	.link = mirror_link,
	.chmod = mirror_chmod,
	.chown = mirror_chown,
	.truncate = mirror_truncate,
	.utimens = mirror_utimens,
	.open = mirror_open,
	.create = mirror_create,
	.read_buf = mirror_read_buf,
	.write_buf = mirror_write_buf,
	.flush = mirror_flush,
	.release = mirror_release,
	.fsync = mirror_fsync,
	.statfs = mirror_statfs,
	.opendir = mirror_opendir,
	.readdir = mirror_readdir,
	.releasedir = mirror_releasedir,
	.fsyncdir = mirror_fsyncdir,
	.fallocate = mirror_fallocate,
	.lseek = mirror_lseek,
	.copy_file_range = mirror_copy_range,
	.flock = mirror_flock,
	.getxattr = mirror_getxattr,
	.setxattr = mirror_setxattr,
	.init = mirror_init,
	.destroy = mirror_destroy,
};

/* The daemon changes its working directory to "/": resolve paths before that. */
static char *absolute(const char *path)
{
	char cwd[PATH_MAX], *out;

	if (path[0] == '/')
		return strdup(path);
	if (!getcwd(cwd, sizeof(cwd)) || asprintf(&out, "%s/%s", cwd, path) < 0)
		return NULL;
	return out;
}

int main(int argc, char *argv[])
{
	struct fuse_args args = FUSE_ARGS_INIT(argc, argv);
	int ret;

	if (fuse_opt_parse(&args, &opt, option_spec, NULL) == -1)
		return 1;
	if (opt.help) {
		printf("usage: %s -o root=DIR[,options] <mountpoint>\n\n"
		       "    root=DIR       directory to mirror (required)\n"
		       "    writeback      let the kernel delay writes (FUSE_WRITEBACK_CACHE)\n"
		       "    direct         bypass the page cache (FOPEN_DIRECT_IO)\n"
		       "    direct_mmap    allow shared mmap() with direct\n"
		       "    keep           keep cached data and listings across open()\n"
		       "    timeout=SEC    entry and attribute timeout (1.0)\n"
		       "    nosplice       copy instead of splice() on /dev/fuse\n"
		       "    stats=FILE     write the statistics to FILE at unmount\n\n", argv[0]);
		fuse_opt_add_arg(&args, "--help");
		args.argv[0][0] = '\0';
	} else {
		if (!opt.root) {
			fprintf(stderr, "mirrorfs: -o root=DIR is required\n");
			return 1;
		}
		root_fd = open(opt.root, O_PATH | O_DIRECTORY | O_CLOEXEC);
		if (root_fd < 0) {
			perror(opt.root);
			return 1;
		}
		if (opt.stats && !(opt.stats = absolute(opt.stats))) {
			perror("mirrorfs");
			return 1;
		}
		umask(0);	/* the kernel already applied the caller's umask */
	}
	ret = fuse_main(args.argc, args.argv, &mirror_ops, NULL);
	fuse_opt_free_args(&args);
	return ret;
}
