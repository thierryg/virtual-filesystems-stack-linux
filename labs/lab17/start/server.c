// SPDX-License-Identifier: GPL-2.0-only
/*
 * tinyfs-fuse - tinyfs in user space, on the libfuse low-level API.
 *
 *   tinyfs-fuse IMAGE MOUNTPOINT [-f] [-d] [-s] [-o ro,timeout=SECONDS,keep_cache,writeback]
 *
 * What it teaches: the low-level API works with inode numbers, so the operations below
 * have almost the same shape as the methods of a kernel filesystem. What differs is who
 * keeps the caches and the references: here the kernel keeps them, and tells the server
 * with LOOKUP and FORGET.
 *
 * One read-write lock protects everything. Operations that only read take it shared.
 */
#define FUSE_USE_VERSION FUSE_MAKE_VERSION(3, 17)
#include <endian.h>
#include <errno.h>
#include <fuse_lowlevel.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "tinyfs.h"

#define ZERO_LEN	(1U << 20)
#define UNKNOWN_INO	0xffffffff	/* what libfuse uses when it has no number to give */

struct options {
	char *image;
	double timeout;
	int keep_cache;
	int writeback;
	int ro;
};

static struct options opts = { .timeout = 1.0 };
static struct tfs fs;
static pthread_rwlock_t lock = PTHREAD_RWLOCK_INITIALIZER;
static _Atomic uint64_t *nlookup;	/* kernel references, one counter per inode */
static void *zeros;			/* read-only zero pages, for the holes */

#define SLOT_TO_OFF(slot)	((off_t)(slot) + 2)	/* 0 and 1 are "." and ".." */

static void fill_attr(uint32_t ino, const struct tinyfs_inode *inode, struct stat *st)
{
	memset(st, 0, sizeof(*st));
	st->st_ino = ino;
	st->st_mode = le16toh(inode->i_mode);
	st->st_nlink = le32toh(inode->i_nlink);
	st->st_uid = le32toh(inode->i_uid);
	st->st_gid = le32toh(inode->i_gid);
	st->st_size = le64toh(inode->i_size);
	st->st_blksize = TINYFS_BLOCK_SIZE;
	st->st_blocks = (blkcnt_t)tfs_inode_blocks(inode) * (TINYFS_BLOCK_SIZE / 512);
	st->st_atim = (struct timespec){ le64toh(inode->i_atime), le32toh(inode->i_atime_nsec) };
	st->st_mtim = (struct timespec){ le64toh(inode->i_mtime), le32toh(inode->i_mtime_nsec) };
	st->st_ctim = (struct timespec){ le64toh(inode->i_ctime), le32toh(inode->i_ctime_nsec) };
}

/* Fill an entry and take the kernel reference that goes with it. Lock held. */
static int get_entry(uint32_t ino, struct fuse_entry_param *e)
{
	struct tinyfs_inode *inode;
	int err = tfs_iget(&fs, ino, &inode);

	if (err)
		return err;
	if (!inode->i_nlink)			/* it has a name, or we would not be here */
		return -EUCLEAN;
	memset(e, 0, sizeof(*e));
	e->ino = ino;
	e->generation = le32toh(inode->i_generation);
	e->attr_timeout = e->entry_timeout = opts.timeout;
	fill_attr(ino, inode, &e->attr);
	atomic_fetch_add(&nlookup[ino], 1);
	return 0;
}

/* Drop kernel references; free the inode after the last one if it has no name. */
static void forget_one(fuse_ino_t ino, uint64_t count)
{
	if (ino >= fs.inodes)
		return;
	pthread_rwlock_wrlock(&lock);
	if (atomic_fetch_sub(&nlookup[ino], count) == count && !fs.table[ino].i_nlink && !fs.ro)
		tfs_free_inode(&fs, ino);
	pthread_rwlock_unlock(&lock);
}

static void reply_entry(fuse_req_t req, int err, const struct fuse_entry_param *e)
{
	if (err)
		fuse_reply_err(req, -err);
	else if (fuse_reply_entry(req, e))
		forget_one(e->ino, 1);		/* the caller was interrupted: nobody has the entry */
}

/* ---- mount and unmount ------------------------------------------------------------ */

static void op_init(void *userdata, struct fuse_conn_info *conn)
{
	(void)userdata;
	if (opts.writeback)
		fuse_set_feature_flag(conn, FUSE_CAP_WRITEBACK_CACHE);
}

static void op_destroy(void *userdata)
{
	(void)userdata;
	/* The kernel does not send FORGET at unmount: free what was unlinked while open. */
	for (uint32_t ino = TINYFS_ROOT_INO; ino < fs.inodes; ino++)
		if (nlookup[ino] && !fs.table[ino].i_nlink && !fs.ro)
			tfs_free_inode(&fs, ino);
}

/* ---- names ------------------------------------------------------------------------ */

static void op_lookup(fuse_req_t req, fuse_ino_t parent, const char *name)
{
	struct fuse_entry_param e = { .entry_timeout = opts.timeout };
	struct tinyfs_inode *dir;
	uint32_t slot, ino;
	int err;

	pthread_rwlock_rdlock(&lock);
	err = tfs_iget(&fs, parent, &dir);
	if (!err)
		err = tfs_dir_find(&fs, dir, name, &slot, &ino);
	if (!err)
		err = get_entry(ino, &e);
	pthread_rwlock_unlock(&lock);
	if (err == -ENOENT)
		fuse_reply_entry(req, &e);	/* ino 0: a negative entry that the kernel can cache */
	else
		reply_entry(req, err, &e);
}

static void op_forget(fuse_req_t req, fuse_ino_t ino, uint64_t count)
{
	forget_one(ino, count);
	fuse_reply_none(req);
}

static void op_forget_multi(fuse_req_t req, size_t count, struct fuse_forget_data *forgets)
{
	for (size_t i = 0; i < count; i++)
		forget_one(forgets[i].ino, forgets[i].nlookup);
	fuse_reply_none(req);
}

/* Create an inode with its name. @target is the content of a symbolic link. */
static int make_node(fuse_req_t req, fuse_ino_t parent, const char *name, mode_t mode,
		     const char *target, struct fuse_entry_param *e)
{
	const struct fuse_ctx *ctx = fuse_req_ctx(req);
	struct tinyfs_inode *dir, *inode;
	uint32_t ino, slot;
	int err;

	if (!S_ISREG(mode) && !S_ISDIR(mode) && !S_ISLNK(mode))
		return -EPERM;
	pthread_rwlock_wrlock(&lock);
	err = tfs_iget(&fs, parent, &dir);
	if (err)
		goto out;
	err = tfs_dir_find(&fs, dir, name, &slot, &ino);
	if (err != -ENOENT) {
		err = err ? err : -EEXIST;
		goto out;
	}
	if (!dir->i_nlink)
		goto out;			/* removed directory: err is -ENOENT */
	if (S_ISDIR(mode) && le32toh(dir->i_nlink) >= TINYFS_LINK_MAX) {
		err = -EMLINK;
		goto out;
	}
	err = tfs_new_inode(&fs, dir, mode, ctx->uid, ctx->gid, &ino);
	if (err)
		goto out;
	inode = &fs.table[ino];
	if (target) {
		char block[TINYFS_BLOCK_SIZE] = { 0 };
		struct tfs_run run;

		memcpy(block, target, strlen(target));
		err = tfs_map_create(&fs, inode, 0, 1, &run);
		if (!err)
			err = tfs_pwrite(&fs, block, sizeof(block),
					 (uint64_t)run.phys << TINYFS_BLOCK_BITS);
		inode->i_size = htole64(strlen(target));
	}
	if (!err)
		err = tfs_dir_add(&fs, dir, name, ino, mode);
	if (!err && S_ISDIR(mode))
		dir->i_nlink = htole32(le32toh(dir->i_nlink) + 1);
	if (!err)
		err = get_entry(ino, e);
	else
		tfs_free_inode(&fs, ino);
out:
	pthread_rwlock_unlock(&lock);
	return err;
}

static void op_mknod(fuse_req_t req, fuse_ino_t parent, const char *name, mode_t mode, dev_t rdev)
{
	struct fuse_entry_param e;

	(void)rdev;
	reply_entry(req, make_node(req, parent, name, mode, NULL, &e), &e);
}

static void op_mkdir(fuse_req_t req, fuse_ino_t parent, const char *name, mode_t mode)
{
	struct fuse_entry_param e;

	reply_entry(req, make_node(req, parent, name, S_IFDIR | (mode & 07777), NULL, &e), &e);
}

static void op_symlink(fuse_req_t req, const char *target, fuse_ino_t parent, const char *name)
{
	struct fuse_entry_param e;

	if (strlen(target) > TINYFS_SYMLINK_MAX)
		fuse_reply_err(req, ENAMETOOLONG);
	else
		reply_entry(req, make_node(req, parent, name, S_IFLNK | 0777, target, &e), &e);
}

static void op_create(fuse_req_t req, fuse_ino_t parent, const char *name, mode_t mode,
		      struct fuse_file_info *fi)
{
	struct fuse_entry_param e;
	int err = make_node(req, parent, name, S_IFREG | (mode & 07777), NULL, &e);

	fi->keep_cache = opts.keep_cache;
	if (err)
		fuse_reply_err(req, -err);
	else if (fuse_reply_create(req, &e, fi))
		forget_one(e.ino, 1);
}

static void op_link(fuse_req_t req, fuse_ino_t ino, fuse_ino_t parent, const char *name)
{
	struct tinyfs_inode *inode, *dir;
	struct fuse_entry_param e;
	uint32_t slot, found;
	int err;

	pthread_rwlock_wrlock(&lock);
	err = tfs_iget(&fs, ino, &inode);
	if (!err)
		err = tfs_iget(&fs, parent, &dir);
	if (!err && !dir->i_nlink)
		err = -ENOENT;
	if (!err && le32toh(inode->i_nlink) >= TINYFS_LINK_MAX)
		err = -EMLINK;
	if (!err) {
		err = tfs_dir_find(&fs, dir, name, &slot, &found);
		err = err == -ENOENT ? 0 : err ? err : -EEXIST;
	}
	if (!err)
		err = tfs_dir_add(&fs, dir, name, ino, le16toh(inode->i_mode));
	if (!err) {
		inode->i_nlink = htole32(le32toh(inode->i_nlink) + 1);
		tfs_touch(inode, false);
		err = get_entry(ino, &e);
	}
	pthread_rwlock_unlock(&lock);
	reply_entry(req, err, &e);
}

/* One name less. The inode itself is freed by the last FORGET, never here. Lock held. */
static void drop_link(uint32_t ino, struct tinyfs_inode *inode)
{
	/*
	 * TODO 3: a removed directory has no link left, a file has one link less. If this was
	 * the last name and the kernel holds no reference, free the inode here. If the kernel
	 * still holds one, who frees it, and when? See forget_one() and op_destroy().
	 */
	(void)ino;
	inode->i_nlink = htole32(le32toh(inode->i_nlink) - 1);
	tfs_touch(inode, false);
}

static int remove_name(fuse_ino_t parent, const char *name, bool want_dir)
{
	struct tinyfs_inode *dir, *inode;
	uint32_t slot, ino;
	bool is_dir;
	int err = tfs_iget(&fs, parent, &dir);

	if (!err)
		err = tfs_dir_find(&fs, dir, name, &slot, &ino);
	if (!err)
		err = tfs_iget(&fs, ino, &inode);
	if (err)
		return err;
	is_dir = S_ISDIR(le16toh(inode->i_mode));
	if (is_dir != want_dir)
		return want_dir ? -ENOTDIR : -EISDIR;
	if (!inode->i_nlink || (is_dir && le32toh(dir->i_nlink) <= 2)) {
		tfs_corrupt(&fs, ino, "link count too low");
		return -EUCLEAN;
	}
	if (is_dir) {
		err = tfs_dir_empty(&fs, inode);
		if (err <= 0)
			return err ? err : -ENOTEMPTY;
	}
	err = tfs_dir_set(&fs, dir, slot, 0, 0);
	if (err)
		return err;
	if (is_dir)
		dir->i_nlink = htole32(le32toh(dir->i_nlink) - 1);
	drop_link(ino, inode);
	return 0;
}

static void op_unlink(fuse_req_t req, fuse_ino_t parent, const char *name)
{
	pthread_rwlock_wrlock(&lock);
	int err = remove_name(parent, name, false);
	pthread_rwlock_unlock(&lock);
	fuse_reply_err(req, -err);
}

static void op_rmdir(fuse_req_t req, fuse_ino_t parent, const char *name)
{
	pthread_rwlock_wrlock(&lock);
	int err = remove_name(parent, name, true);
	pthread_rwlock_unlock(&lock);
	fuse_reply_err(req, -err);
}

/* The kernel has already refused to move a directory into itself. */
static int do_rename(fuse_ino_t parent, const char *name, fuse_ino_t newparent,
		     const char *newname, unsigned int flags)
{
	struct tinyfs_inode *odir, *ndir, *inode, *target = NULL;
	uint32_t oslot, nslot, ino, tino;
	mode_t mode;
	bool is_dir;
	int err;

	if (flags & ~1U)			/* RENAME_NOREPLACE only */
		return -EINVAL;
	err = tfs_iget(&fs, parent, &odir);
	if (!err)
		err = tfs_iget(&fs, newparent, &ndir);
	if (!err)
		err = tfs_dir_find(&fs, odir, name, &oslot, &ino);
	if (!err)
		err = tfs_iget(&fs, ino, &inode);
	if (err)
		return err;
	mode = le16toh(inode->i_mode);
	is_dir = S_ISDIR(mode);
	err = tfs_dir_find(&fs, ndir, newname, &nslot, &tino);
	if (err && err != -ENOENT)
		return err;
	if (!err) {
		if (flags)
			return -EEXIST;
		if (tino == ino)
			return 0;		/* two names of one file: nothing to do */
		err = tfs_iget(&fs, tino, &target);
		if (err)
			return err;
		if (S_ISDIR(le16toh(target->i_mode)) != is_dir)
			return is_dir ? -ENOTDIR : -EISDIR;
		if (is_dir) {
			err = tfs_dir_empty(&fs, target);
			if (err <= 0)
				return err ? err : -ENOTEMPTY;
		}
		err = tfs_dir_set(&fs, ndir, nslot, ino, mode);
	} else {
		if (!ndir->i_nlink)
			return -ENOENT;
		if (is_dir && parent != newparent && le32toh(ndir->i_nlink) >= TINYFS_LINK_MAX)
			return -EMLINK;
		err = tfs_dir_add(&fs, ndir, newname, ino, mode);
	}
	if (err)
		return err;
	err = tfs_dir_set(&fs, odir, oslot, 0, 0);
	if (err)
		return err;
	tfs_touch(inode, false);
	/*
	 * TODO 4: when a directory moves, the link counts of the two parents change. Think of
	 * three cases: another parent, the same parent, and a target directory that is replaced.
	 */
	if (target)
		drop_link(tino, target);
	return 0;
}

static void op_rename(fuse_req_t req, fuse_ino_t parent, const char *name, fuse_ino_t newparent,
		      const char *newname, unsigned int flags)
{
	pthread_rwlock_wrlock(&lock);
	int err = do_rename(parent, name, newparent, newname, flags);
	pthread_rwlock_unlock(&lock);
	fuse_reply_err(req, -err);
}

static void op_readlink(fuse_req_t req, fuse_ino_t ino)
{
	char target[TINYFS_BLOCK_SIZE] = { 0 };
	struct tinyfs_inode *inode;
	int err;

	pthread_rwlock_rdlock(&lock);
	err = tfs_iget(&fs, ino, &inode);
	if (!err)
		err = tfs_pread(&fs, target, le64toh(inode->i_size),
				(uint64_t)tfs_map(inode, 0, 1).phys << TINYFS_BLOCK_BITS);
	pthread_rwlock_unlock(&lock);
	if (err)
		fuse_reply_err(req, -err);
	else
		fuse_reply_readlink(req, target);
}

/* ---- readdir ---------------------------------------------------------------------- */

static void do_readdir(fuse_req_t req, fuse_ino_t ino, size_t size, off_t off, bool plus)
{
	struct tinyfs_inode *dir;
	struct tinyfs_dirent de;
	size_t used = 0, n;
	char *buf = malloc(size);
	int err;

	if (!buf) {
		fuse_reply_err(req, ENOMEM);
		return;
	}
	pthread_rwlock_rdlock(&lock);
	err = tfs_iget(&fs, ino, &dir);
	for (; !err; off++) {
		struct fuse_entry_param e = { .attr.st_ino = UNKNOWN_INO };
		char name[TINYFS_NAME_LEN + 1] = { 0 };

		if (off < 2) {
			memcpy(name, "..", off + 1);
			e.attr.st_mode = S_IFDIR;
			if (off == 0)
				e.attr.st_ino = ino;
		} else {
			int ret = tfs_dir_read(&fs, dir, off - 2, &de);

			if (ret == 0)
				continue;
			if (ret < 0) {
				err = ret == -ENOENT ? 0 : ret;
				break;
			}
			memcpy(name, de.d_name, de.d_name_len);
			e.attr.st_ino = le32toh(de.d_ino);
			e.attr.st_mode = de.d_type == TINYFS_FT_DIR ? S_IFDIR :
					 de.d_type == TINYFS_FT_LNK ? S_IFLNK : S_IFREG;
			if (plus) {		/* each entry counts as a lookup, except the dots */
				err = get_entry(le32toh(de.d_ino), &e);
				if (err)
					break;
			}
		}
		n = plus ? fuse_add_direntry_plus(req, buf + used, size - used, name, &e, off + 1)
			 : fuse_add_direntry(req, buf + used, size - used, name, &e.attr, off + 1);
		if (n > size - used) {		/* it did not fit: give the reference back */
			if (e.ino)
				atomic_fetch_sub(&nlookup[e.ino], 1);
			break;
		}
		used += n;
	}
	pthread_rwlock_unlock(&lock);
	if (err && !used)
		fuse_reply_err(req, -err);
	else
		fuse_reply_buf(req, buf, used);
	free(buf);
}

static void op_readdir(fuse_req_t req, fuse_ino_t ino, size_t size, off_t off,
		       struct fuse_file_info *fi)
{
	(void)fi;
	do_readdir(req, ino, size, off, false);
}

static void op_readdirplus(fuse_req_t req, fuse_ino_t ino, size_t size, off_t off,
			   struct fuse_file_info *fi)
{
	(void)fi;
	do_readdir(req, ino, size, off, true);
}

/* ---- attributes ------------------------------------------------------------------- */

static void op_getattr(fuse_req_t req, fuse_ino_t ino, struct fuse_file_info *fi)
{
	struct tinyfs_inode *inode;
	struct stat st;
	int err;

	(void)fi;
	pthread_rwlock_rdlock(&lock);
	err = tfs_iget(&fs, ino, &inode);
	if (!err)
		fill_attr(ino, inode, &st);
	pthread_rwlock_unlock(&lock);
	if (err)
		fuse_reply_err(req, -err);
	else
		fuse_reply_attr(req, &st, opts.timeout);
}

static void op_setattr(fuse_req_t req, fuse_ino_t ino, struct stat *attr, int to_set,
		       struct fuse_file_info *fi)
{
	struct tinyfs_inode *inode;
	struct stat st;
	int err;

	(void)fi;
	pthread_rwlock_wrlock(&lock);
	err = tfs_iget(&fs, ino, &inode);
	if (!err && to_set & FUSE_SET_ATTR_SIZE)
		err = S_ISREG(le16toh(inode->i_mode)) ? tfs_truncate(&fs, inode, attr->st_size)
						      : -EINVAL;
	if (err)
		goto out;
	tfs_touch(inode, to_set & FUSE_SET_ATTR_SIZE);
	if (to_set & FUSE_SET_ATTR_MODE)
		inode->i_mode = htole16((le16toh(inode->i_mode) & S_IFMT) | (attr->st_mode & 07777));
	if (to_set & FUSE_SET_ATTR_UID)
		inode->i_uid = htole32(attr->st_uid);
	if (to_set & FUSE_SET_ATTR_GID)
		inode->i_gid = htole32(attr->st_gid);
	if (to_set & FUSE_SET_ATTR_ATIME_NOW) {
		inode->i_atime = inode->i_ctime;
		inode->i_atime_nsec = inode->i_ctime_nsec;
	} else if (to_set & FUSE_SET_ATTR_ATIME) {
		inode->i_atime = htole64(attr->st_atim.tv_sec);
		inode->i_atime_nsec = htole32(attr->st_atim.tv_nsec);
	}
	if (to_set & FUSE_SET_ATTR_MTIME_NOW) {
		inode->i_mtime = inode->i_ctime;
		inode->i_mtime_nsec = inode->i_ctime_nsec;
	} else if (to_set & FUSE_SET_ATTR_MTIME) {
		inode->i_mtime = htole64(attr->st_mtim.tv_sec);
		inode->i_mtime_nsec = htole32(attr->st_mtim.tv_nsec);
	}
	if (to_set & FUSE_SET_ATTR_CTIME) {	/* only with the writeback cache */
		inode->i_ctime = htole64(attr->st_ctim.tv_sec);
		inode->i_ctime_nsec = htole32(attr->st_ctim.tv_nsec);
	}
	fill_attr(ino, inode, &st);
out:
	pthread_rwlock_unlock(&lock);
	if (err)
		fuse_reply_err(req, -err);
	else
		fuse_reply_attr(req, &st, opts.timeout);
}

/* ---- file data -------------------------------------------------------------------- */

static void op_open(fuse_req_t req, fuse_ino_t ino, struct fuse_file_info *fi)
{
	struct tinyfs_inode *inode;
	int err = 0;

	if (fi->flags & O_TRUNC) {		/* FUSE_CAP_ATOMIC_O_TRUNC is on by default */
		pthread_rwlock_wrlock(&lock);
		err = tfs_iget(&fs, ino, &inode);
		if (!err)
			err = tfs_truncate(&fs, inode, 0);
		if (!err)
			tfs_touch(inode, true);
		pthread_rwlock_unlock(&lock);
	}
	fi->keep_cache = opts.keep_cache;
	if (err)
		fuse_reply_err(req, -err);
	else
		fuse_reply_open(req, fi);
}

/*
 * The reply is a list of ranges of the image: libfuse can splice them to /dev/fuse, and
 * the data does not pass through this process. A hole is a range of zero pages.
 */
static void op_read(fuse_req_t req, fuse_ino_t ino, size_t size, off_t off,
		    struct fuse_file_info *fi)
{
	size_t max = 2 * TINYFS_EXTENTS + 2 + size / ZERO_LEN, done = 0;
	struct fuse_bufvec *vec = calloc(1, sizeof(*vec) + max * sizeof(vec->buf[0]));
	struct tinyfs_inode *inode;
	uint64_t end;
	int err;

	(void)fi;
	if (!vec) {
		fuse_reply_err(req, ENOMEM);
		return;
	}
	pthread_rwlock_rdlock(&lock);		/* held until the data is copied: see truncate */
	err = tfs_iget(&fs, ino, &inode);
	if (err) {
		pthread_rwlock_unlock(&lock);
		fuse_reply_err(req, -err);
		free(vec);
		return;
	}
	end = le64toh(inode->i_size);
	if ((uint64_t)off >= end)
		size = 0;
	else if (size > end - off)
		size = end - off;
	while (done < size) {
		uint64_t pos = off + done;
		uint32_t in = pos & (TINYFS_BLOCK_SIZE - 1);
		struct tfs_run run = tfs_map(inode, pos >> TINYFS_BLOCK_BITS,
					     (size - done + in + TINYFS_BLOCK_SIZE - 1) >> TINYFS_BLOCK_BITS);
		size_t len = ((size_t)run.len << TINYFS_BLOCK_BITS) - in;
		struct fuse_buf *b = &vec->buf[vec->count++];

		if (len > size - done)
			len = size - done;
		if (run.phys) {
			b->flags = FUSE_BUF_IS_FD | FUSE_BUF_FD_SEEK | FUSE_BUF_FD_RETRY;
			b->fd = fs.fd;
			b->pos = ((off_t)run.phys << TINYFS_BLOCK_BITS) + in;
		} else {
			b->mem = zeros;
			if (len > ZERO_LEN)
				len = ZERO_LEN;
		}
		b->size = len;
		done += len;
	}
	if (size)
		fuse_reply_data(req, vec, 0);
	else
		fuse_reply_buf(req, NULL, 0);
	pthread_rwlock_unlock(&lock);
	free(vec);
}

static void op_write_buf(fuse_req_t req, fuse_ino_t ino, struct fuse_bufvec *in, off_t off,
			 struct fuse_file_info *fi)
{
	size_t size = fuse_buf_size(in), done = 0;
	struct tinyfs_inode *inode;
	int err;

	pthread_rwlock_wrlock(&lock);
	err = tfs_iget(&fs, ino, &inode);
	if (!err && off + size > TINYFS_MAX_SIZE)
		err = -EFBIG;
	while (!err && done < size) {
		uint64_t pos = off + done, disk;
		uint32_t lblk = pos >> TINYFS_BLOCK_BITS, skip = pos & (TINYFS_BLOCK_SIZE - 1);
		struct fuse_bufvec out = FUSE_BUFVEC_INIT(0);
		struct tfs_run run;
		size_t len, room;
		ssize_t n;

		err = tfs_map_create(&fs, inode, lblk,
				     (size - done + skip + TINYFS_BLOCK_SIZE - 1) >> TINYFS_BLOCK_BITS, &run);
		if (err)
			break;
		disk = (uint64_t)run.phys << TINYFS_BLOCK_BITS;
		room = ((size_t)run.len << TINYFS_BLOCK_BITS) - skip;
		len = room < size - done ? room : size - done;
		if (run.fresh) {		/* new blocks: clear what this write does not cover */
			err = tfs_zero(&fs, disk, skip);
			if (!err)
				err = tfs_zero(&fs, disk + skip + len, room - len);
		}
		out.buf[0] = (struct fuse_buf){ .size = len, .fd = fs.fd, .pos = disk + skip,
			.flags = FUSE_BUF_IS_FD | FUSE_BUF_FD_SEEK | FUSE_BUF_FD_RETRY };
		if (!err) {
			n = fuse_buf_copy(&out, in, 0);
			if (n < (ssize_t)len)
				err = n < 0 ? n : -EIO;
			else
				done += n;
		}
		if (pos + len > le64toh(inode->i_size) && !err)
			inode->i_size = htole64(pos + len);
		if (err && run.fresh) {		/* do not expose blocks with undefined content */
			for (uint32_t b = 0; b < run.len; b++)
				tfs_zero(&fs, disk + ((uint64_t)b << TINYFS_BLOCK_BITS), TINYFS_BLOCK_SIZE);
			if (pos >= le64toh(inode->i_size))
				tfs_truncate(&fs, inode, le64toh(inode->i_size));
		}
	}
	/* Writeback from the kernel's page cache is not a write by the application. */
	if (done && !fi->writepage)
		tfs_touch(inode, true);
	pthread_rwlock_unlock(&lock);
	if (done || !size)
		fuse_reply_write(req, done);
	else
		fuse_reply_err(req, -err);
}

static void op_fsync(fuse_req_t req, fuse_ino_t ino, int datasync, struct fuse_file_info *fi)
{
	(void)ino;
	(void)datasync;
	(void)fi;
	/* Data and metadata are both in the page cache of the image. */
	fuse_reply_err(req, fsync(fs.fd) ? errno : 0);
}

static void op_statfs(fuse_req_t req, fuse_ino_t ino)
{
	struct statvfs st = { .f_bsize = TINYFS_BLOCK_SIZE, .f_frsize = TINYFS_BLOCK_SIZE };

	(void)ino;
	pthread_rwlock_rdlock(&lock);
	st.f_blocks = fs.blocks - fs.l.data_start;
	st.f_bfree = st.f_bavail = fs.free_blocks;
	st.f_files = fs.inodes - 1;
	st.f_ffree = st.f_favail = fs.free_inodes;
	st.f_namemax = TINYFS_NAME_LEN;
	pthread_rwlock_unlock(&lock);
	fuse_reply_statfs(req, &st);
}

static const struct fuse_lowlevel_ops ops = {
	.init		= op_init,
	.destroy	= op_destroy,
	.lookup		= op_lookup,
	.forget		= op_forget,
	.forget_multi	= op_forget_multi,
	.getattr	= op_getattr,
	.setattr	= op_setattr,
	.readlink	= op_readlink,
	.mknod		= op_mknod,
	.mkdir		= op_mkdir,
	.unlink		= op_unlink,
	.rmdir		= op_rmdir,
	.symlink	= op_symlink,
	.rename		= op_rename,
	.link		= op_link,
	.open		= op_open,
	.create		= op_create,
	.read		= op_read,
	.write_buf	= op_write_buf,
	.fsync		= op_fsync,
	.fsyncdir	= op_fsync,
	.readdir	= op_readdir,
	.readdirplus	= op_readdirplus,
	.statfs		= op_statfs,
};

/* ---- main ------------------------------------------------------------------------- */

enum { KEY_RO };

static const struct fuse_opt opt_spec[] = {
	{ "timeout=%lf", offsetof(struct options, timeout), 0 },
	{ "keep_cache", offsetof(struct options, keep_cache), 1 },
	{ "writeback", offsetof(struct options, writeback), 1 },
	FUSE_OPT_KEY("ro", KEY_RO),
	FUSE_OPT_END
};

static int opt_proc(void *data, const char *arg, int key, struct fuse_args *outargs)
{
	struct options *o = data;

	(void)outargs;
	if (key == FUSE_OPT_KEY_NONOPT && !o->image) {
		o->image = strdup(arg);
		return 0;			/* consumed: the next one is the mount point */
	}
	if (key == KEY_RO)
		o->ro = 1;
	return 1;
}

int main(int argc, char **argv)
{
	struct fuse_args args = FUSE_ARGS_INIT(argc, argv);
	struct fuse_cmdline_opts cmd = { 0 };
	struct fuse_loop_config *config = NULL;
	struct fuse_session *se = NULL;
	char mount_opts[4200];
	int err, ret = 1;

	if (fuse_opt_parse(&args, &opts, opt_spec, opt_proc) || fuse_parse_cmdline(&args, &cmd))
		return 1;
	if (cmd.show_help || !opts.image || !cmd.mountpoint) {
		printf("usage: tinyfs-fuse IMAGE MOUNTPOINT [options]\n"
		       "    -o ro                  read-only\n"
		       "    -o timeout=SECONDS     entry and attribute timeout (1.0)\n"
		       "    -o keep_cache          keep cached data across open()\n"
		       "    -o writeback           enable the writeback cache\n");
		fuse_cmdline_help();
		fuse_lowlevel_help();
		return cmd.show_help ? 0 : 1;
	}
	/* The kernel checks the permissions: the server only stores them. */
	snprintf(mount_opts, sizeof(mount_opts), "-odefault_permissions,subtype=tinyfs,fsname=%s",
		 opts.image);
	if (fuse_opt_add_arg(&args, mount_opts))
		return 1;

	err = tfs_open(&fs, opts.image, opts.ro);
	if (err) {
		fprintf(stderr, "tinyfs-fuse: %s: %s\n", opts.image, strerror(-err));
		return 1;
	}
	nlookup = calloc(fs.inodes, sizeof(*nlookup));
	zeros = mmap(NULL, ZERO_LEN, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	config = fuse_loop_cfg_create();
	if (!nlookup || zeros == MAP_FAILED || !config)
		goto out;
	nlookup[TINYFS_ROOT_INO] = 1;		/* the root is never looked up */

	se = fuse_session_new(&args, &ops, sizeof(ops), NULL);
	if (!se || fuse_set_signal_handlers(se))
		goto out;
	if (fuse_session_mount(se, cmd.mountpoint))
		goto out_signals;
	fuse_daemonize(cmd.foreground);
	if (cmd.singlethread) {
		ret = fuse_session_loop(se);
	} else {
		fuse_loop_cfg_set_clone_fd(config, cmd.clone_fd);
		fuse_loop_cfg_set_max_threads(config, cmd.max_threads);
		ret = fuse_session_loop_mt(se, config);
	}
	ret = ret != 0;
	fuse_session_unmount(se);
out_signals:
	fuse_remove_signal_handlers(se);
out:
	if (se)
		fuse_session_destroy(se);	/* calls op_destroy() */
	tfs_close(&fs);
	fuse_loop_cfg_destroy(config);
	free(cmd.mountpoint);
	fuse_opt_free_args(&args);
	return ret;
}
