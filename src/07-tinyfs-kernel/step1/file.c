// SPDX-License-Identifier: GPL-2.0-only
/*
 * file.c - file data, read-only.
 *
 * What it teaches: a filesystem that has get_block() reads files through the page cache
 * with no code of its own.
 */
#include <linux/buffer_head.h>
#include <linux/mpage.h>
#include <linux/pagemap.h>

#include "tinyfs.h"

/* ---- address space ---------------------------------------------------------------- */

static int tinyfs_read_folio(struct file *file, struct folio *folio)
{
	return mpage_read_folio(folio, tinyfs_get_block);
}

static void tinyfs_readahead(struct readahead_control *rac)
{
	mpage_readahead(rac, tinyfs_get_block);
}

static sector_t tinyfs_bmap(struct address_space *mapping, sector_t block)
{
	return generic_block_bmap(mapping, block, tinyfs_get_block);
}

const struct address_space_operations tinyfs_aops = {
	.read_folio		= tinyfs_read_folio,
	.readahead		= tinyfs_readahead,
	.invalidate_folio	= block_invalidate_folio,
	.migrate_folio		= buffer_migrate_folio,
	.is_partially_uptodate	= block_is_partially_uptodate,
	.error_remove_folio	= generic_error_remove_folio,
	.bmap			= tinyfs_bmap,
};

/* ---- file operations -------------------------------------------------------------- */

const struct file_operations tinyfs_file_operations = {
	.llseek		= generic_file_llseek,
	.read_iter	= generic_file_read_iter,
	.mmap_prepare	= generic_file_readonly_mmap_prepare,
	.splice_read	= filemap_splice_read,
};
