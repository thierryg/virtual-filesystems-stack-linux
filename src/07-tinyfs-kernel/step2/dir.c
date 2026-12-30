// SPDX-License-Identifier: GPL-2.0-only
/*
 * dir.c - directories as arrays of 128-byte entries, through the page cache.
 *
 * What it teaches: readdir() with stable positions, and changes to directory blocks that
 * writeback never sees half done. i_rwsem of the directory is held by the VFS: shared for
 * lookup and readdir, exclusive for changes.
 */
#include <linux/highmem.h>
#include <linux/iversion.h>
#include <linux/pagemap.h>
#include <linux/writeback.h>

#include "tinyfs.h"

/* Map the entry at @pos. The caller releases it with folio_release_kmap(folio, de). */
static struct tinyfs_dirent *get_dirent(struct inode *dir, loff_t pos, struct folio **foliop)
{
	struct folio *folio = read_mapping_folio(dir->i_mapping, pos >> PAGE_SHIFT, NULL);

	if (IS_ERR(folio))
		return ERR_CAST(folio);
	*foliop = folio;
	return kmap_local_folio(folio, offset_in_folio(folio, pos));
}

/* The block comes from the disk: check an entry each time, before it is used. */
static int check_dirent(struct inode *dir, const struct tinyfs_dirent *de, loff_t pos)
{
	if (le32_to_cpu(de->d_ino) < TINYFS_SB(dir->i_sb)->s_inodes_count &&
	    de->d_name_len && de->d_name_len <= TINYFS_NAME_LEN &&
	    !memchr(de->d_name, '/', de->d_name_len) && !memchr(de->d_name, 0, de->d_name_len))
		return 0;
	tinyfs_error(dir->i_sb, "directory %llu: invalid entry at offset %lld", dir->i_ino, pos);
	return -EFSCORRUPTED;
}

typedef int (*dirent_fn)(const struct tinyfs_dirent *de, loff_t pos, void *data);

/*
 * Call @fn for each entry in use from @pos, until it returns non-zero. *free, if given,
 * receives the position of the first free slot.
 */
static int for_each_dirent(struct inode *dir, loff_t pos, dirent_fn fn, void *data, loff_t *free)
{
	while (pos < dir->i_size) {
		struct tinyfs_dirent *base, *de;
		struct folio *folio;
		int ret = 0;

		base = get_dirent(dir, pos, &folio);
		if (IS_ERR(base))
			return PTR_ERR(base);
		de = base;
		do {
			if (de->d_ino) {
				ret = check_dirent(dir, de, pos);
				if (!ret)
					ret = fn(de, pos, data);
			} else if (free && *free < 0) {
				*free = pos;
			}
			de++;
			pos += TINYFS_DIRENT_SIZE;
		} while (!ret && pos < dir->i_size && offset_in_page(pos));
		folio_release_kmap(folio, base);
		if (ret)
			return ret;
		cond_resched();
	}
	return 0;
}

/* ---- readdir ---------------------------------------------------------------------- */

static int emit_dirent(const struct tinyfs_dirent *de, loff_t pos, void *data)
{
	static const unsigned char types[] = {
		[TINYFS_FT_REG] = DT_REG, [TINYFS_FT_DIR] = DT_DIR, [TINYFS_FT_LNK] = DT_LNK,
	};
	unsigned char type = de->d_type < ARRAY_SIZE(types) ? types[de->d_type] : DT_UNKNOWN;
	struct dir_context *ctx = data;

	ctx->pos = 2 + pos / TINYFS_DIRENT_SIZE;
	if (!dir_emit(ctx, de->d_name, de->d_name_len, le32_to_cpu(de->d_ino), type))
		return 1;			/* the buffer is full: come back to this entry */
	ctx->pos++;
	return 0;
}

/* Positions 0 and 1 are the dots; position 2 + n is slot n, and slots never move. */
static int tinyfs_iterate(struct file *file, struct dir_context *ctx)
{
	struct inode *dir = file_inode(file);
	int ret;

	if (!dir_emit_dots(file, ctx))
		return 0;
	if (ctx->pos - 2 >= dir->i_size / TINYFS_DIRENT_SIZE)
		return 0;
	ret = for_each_dirent(dir, (ctx->pos - 2) * TINYFS_DIRENT_SIZE, emit_dirent, ctx, NULL);
	if (!ret)
		ctx->pos = 2 + dir->i_size / TINYFS_DIRENT_SIZE;
	return min(ret, 0);
}

const struct file_operations tinyfs_dir_operations = {
	.llseek		= generic_file_llseek,
	.read		= generic_read_dir,
	.iterate_shared	= tinyfs_iterate,
	.fsync		= simple_fsync,
};

/* ---- search ----------------------------------------------------------------------- */

struct search {
	const struct qstr *name;
	loff_t pos;
	u32 ino;
};

static int match_dirent(const struct tinyfs_dirent *de, loff_t pos, void *data)
{
	struct search *s = data;

	if (de->d_name_len != s->name->len || memcmp(de->d_name, s->name->name, s->name->len))
		return 0;
	s->pos = pos;
	s->ino = le32_to_cpu(de->d_ino);
	return 1;
}

int tinyfs_find_entry(struct inode *dir, const struct qstr *name, u32 *ino, loff_t *pos)
{
	struct search s = { .name = name };
	int ret = for_each_dirent(dir, 0, match_dirent, &s, NULL);

	if (ret <= 0)
		return ret ? ret : -ENOENT;
	*ino = s.ino;
	*pos = s.pos;
	return 0;
}

static int any_dirent(const struct tinyfs_dirent *de, loff_t pos, void *data)
{
	return 1;
}

/* 1: empty, 0: not empty, negative: error. The dots are not stored. */
int tinyfs_empty_dir(struct inode *dir)
{
	int ret = for_each_dirent(dir, 0, any_dirent, NULL, NULL);

	return ret < 0 ? ret : !ret;
}

/* ---- changes ---------------------------------------------------------------------- */

static void set_dirent(struct tinyfs_dirent *de, const struct qstr *name, struct inode *inode)
{
	de->d_ino = cpu_to_le32(inode->i_ino);
	de->d_type = S_ISDIR(inode->i_mode) ? TINYFS_FT_DIR :
		     S_ISLNK(inode->i_mode) ? TINYFS_FT_LNK : TINYFS_FT_REG;
	if (name) {
		de->d_name_len = name->len;
		memcpy(de->d_name, name->name, name->len);
		memset(de->d_name + name->len, 0, TINYFS_NAME_LEN - name->len);
	}
}

/*
 * Change @len bytes at @pos: one entry, or a new block that starts with its first entry.
 * The folio stays locked during the change, so writeback sees all of it or nothing.
 */
static int change_dir(struct inode *dir, loff_t pos, unsigned int len, const struct qstr *name,
		      struct inode *inode)
{
	struct tinyfs_dirent *de;
	struct folio *folio;
	int err;

	folio = read_mapping_folio(dir->i_mapping, pos >> PAGE_SHIFT, NULL);
	if (IS_ERR(folio))
		return PTR_ERR(folio);
	folio_lock(folio);
	err = __block_write_begin(folio, pos, len, tinyfs_get_block);
	if (err) {
		folio_unlock(folio);
		folio_put(folio);
		return err;
	}
	de = kmap_local_folio(folio, offset_in_folio(folio, pos));
	if (!inode || len > sizeof(*de))
		memset(de, 0, len);
	if (inode)
		set_dirent(de, name, inode);
	kunmap_local(de);
	block_write_end(pos, len, len, folio);
	if (pos + len > dir->i_size)
		i_size_write(dir, pos + len);
	folio_unlock(folio);
	folio_put(folio);

	inode_set_mtime_to_ts(dir, inode_set_ctime_current(dir));
	inode_inc_iversion(dir);
	mark_inode_dirty(dir);
	if (IS_DIRSYNC(dir)) {
		err = filemap_write_and_wait(dir->i_mapping);
		if (!err)
			err = sync_inode_metadata(dir, 1);
	}
	return err;
}

int tinyfs_add_entry(struct inode *dir, const struct qstr *name, struct inode *inode)
{
	struct search s = { .name = name };
	loff_t free = -1;
	int ret = for_each_dirent(dir, 0, match_dirent, &s, &free);

	if (ret)
		return ret < 0 ? ret : -EEXIST;
	if (free >= 0)
		return change_dir(dir, free, TINYFS_DIRENT_SIZE, name, inode);
	return change_dir(dir, dir->i_size, TINYFS_BLOCK_SIZE, name, inode);
}

/* Point the entry at @pos to @inode, or free the slot when @inode is NULL. */
int tinyfs_set_entry(struct inode *dir, loff_t pos, struct inode *inode)
{
	return change_dir(dir, pos, TINYFS_DIRENT_SIZE, NULL, inode);
}
