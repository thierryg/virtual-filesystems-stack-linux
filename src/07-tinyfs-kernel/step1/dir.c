// SPDX-License-Identifier: GPL-2.0-only
/*
 * dir.c - directories as arrays of 128-byte entries, through the page cache.
 *
 * What it teaches: readdir() with stable positions, and the check of each entry that comes
 * from the disk. The VFS holds i_rwsem of the directory, shared.
 */
#include <linux/highmem.h>
#include <linux/iversion.h>
#include <linux/pagemap.h>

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

/* Call @fn for each entry in use from @pos, until it returns non-zero. */
static int for_each_dirent(struct inode *dir, loff_t pos, dirent_fn fn, void *data)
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
	ret = for_each_dirent(dir, (ctx->pos - 2) * TINYFS_DIRENT_SIZE, emit_dirent, ctx);
	if (!ret)
		ctx->pos = 2 + dir->i_size / TINYFS_DIRENT_SIZE;
	return min(ret, 0);
}

const struct file_operations tinyfs_dir_operations = {
	.llseek		= generic_file_llseek,
	.read		= generic_read_dir,
	.iterate_shared	= tinyfs_iterate,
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
	int ret = for_each_dirent(dir, 0, match_dirent, &s);

	if (ret <= 0)
		return ret ? ret : -ENOENT;
	*ino = s.ino;
	*pos = s.pos;
	return 0;
}
