// SPDX-License-Identifier: GPL-2.0-only
/*
 * super.c - mount and unmount of tinyfs. Step 4 adds statistics, options, and remount.
 *
 * What it teaches: the mount API (struct fs_context), the validation of an untrusted
 * super block, and the order of writes that makes a "clean" flag trustworthy.
 */
#include <linux/blkdev.h>
#include <linux/fs_context.h>
#include <linux/module.h>

#include "tinyfs.h"

static struct kmem_cache *tinyfs_inode_cache;

/* Report corruption. The flag goes to the disk with the next super block. */
void tinyfs_error(struct super_block *sb, const char *fmt, ...)
{
	struct va_format vaf;
	va_list args;

	va_start(args, fmt);
	vaf.fmt = fmt;
	vaf.va = &args;
	pr_err_ratelimited("tinyfs (%s): %pV\n", sb->s_id, &vaf);
	va_end(args);
	WRITE_ONCE(TINYFS_SB(sb)->s_corrupted, true);
}

/* ---- super block ------------------------------------------------------------------ */

/* Write the super block and wait for it. */
static int tinyfs_write_super(struct super_block *sb, bool clean)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	struct buffer_head *bh = sbi->s_sbh;
	u16 state = le16_to_cpu(sbi->s_ts->s_state) & TINYFS_STATE_ERROR;
	u32 free_blocks, free_inodes;

	if (clean)
		state |= TINYFS_STATE_CLEAN;
	if (READ_ONCE(sbi->s_corrupted))
		state |= TINYFS_STATE_ERROR;
	mutex_lock(&sbi->s_alloc_lock);
	free_blocks = sbi->s_free_blocks;
	free_inodes = sbi->s_free_inodes;
	mutex_unlock(&sbi->s_alloc_lock);

	lock_buffer(bh);		/* no write in flight sees half of the update */
	sbi->s_ts->s_state = cpu_to_le16(state);
	sbi->s_ts->s_free_blocks = cpu_to_le32(free_blocks);
	sbi->s_ts->s_free_inodes = cpu_to_le32(free_inodes);
	sbi->s_ts->s_write_time = cpu_to_le64(ktime_get_real_seconds());
	unlock_buffer(bh);
	tinyfs_mark_pinned_dirty(bh);
	return sync_dirty_buffer(bh);
}

/* First everything that the flag describes, then the flag, each with a cache flush. */
static int tinyfs_mark_clean(struct super_block *sb)
{
	int err = sync_blockdev(sb->s_bdev);

	if (!err)
		err = blkdev_issue_flush(sb->s_bdev);
	if (!err)
		err = tinyfs_write_super(sb, true);
	if (!err)
		err = blkdev_issue_flush(sb->s_bdev);
	return err;
}

static int tinyfs_check_super(struct super_block *sb, struct fs_context *fc)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	struct tinyfs_super_block *ts = sbi->s_ts;
	struct tinyfs_layout *l = &sbi->s_layout;

	if (le32_to_cpu(ts->s_magic) != TINYFS_MAGIC)
		return invalf(fc, "tinyfs: no tinyfs super block");
	if (le16_to_cpu(ts->s_version) != TINYFS_VERSION)
		return invalf(fc, "tinyfs: unknown version");
	if (le32_to_cpu(ts->s_block_size) != TINYFS_BLOCK_SIZE)
		return invalf(fc, "tinyfs: unsupported block size");

	sbi->s_blocks_count = le32_to_cpu(ts->s_blocks_count);
	sbi->s_inodes_count = le32_to_cpu(ts->s_inodes_count);
	if (sbi->s_blocks_count < TINYFS_MIN_BLOCKS ||
	    sbi->s_blocks_count > TINYFS_MAX_BLOCKS ||
	    sbi->s_inodes_count < TINYFS_MIN_INODES ||
	    sbi->s_inodes_count > TINYFS_MAX_INODES)
		return invalf(fc, "tinyfs: block or inode count out of range");
	if (((loff_t)sbi->s_blocks_count << TINYFS_BLOCK_BITS) > bdev_nr_bytes(sb->s_bdev))
		return invalf(fc, "tinyfs: the filesystem is larger than the device");

	tinyfs_compute_layout(sbi->s_blocks_count, sbi->s_inodes_count, l);
	if (le32_to_cpu(ts->s_inode_bitmap) != l->inode_bitmap ||
	    le32_to_cpu(ts->s_block_bitmap) != l->block_bitmap ||
	    le32_to_cpu(ts->s_inode_table) != l->inode_table ||
	    le32_to_cpu(ts->s_data_start) != l->data_start ||
	    l->data_start >= sbi->s_blocks_count)
		return invalf(fc, "tinyfs: invalid layout");
	return 0;
}

/* ---- super operations ------------------------------------------------------------- */

static struct inode *tinyfs_alloc_inode(struct super_block *sb)
{
	struct tinyfs_inode_info *ti = alloc_inode_sb(sb, tinyfs_inode_cache, GFP_KERNEL);

	if (!ti)
		return NULL;
	ti->i_count = 0;
	return &ti->vfs_inode;
}

static void tinyfs_free_inode(struct inode *inode)	/* called after an RCU grace period */
{
	kmem_cache_free(tinyfs_inode_cache, TINYFS_I(inode));
}

static void tinyfs_init_once(void *object)
{
	struct tinyfs_inode_info *ti = object;

	init_rwsem(&ti->i_map_sem);
	inode_init_once(&ti->vfs_inode);
}

/* All inodes are gone, and the VFS has written the dirty ones. */
static void tinyfs_put_super(struct super_block *sb)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);

	if (!sb_rdonly(sb) && tinyfs_mark_clean(sb))
		pr_err("tinyfs (%s): the clean flag was not written\n", sb->s_id);
	tinyfs_release_bitmaps(sb);
	brelse(sbi->s_sbh);
	kfree(sbi);
	sb->s_fs_info = NULL;
}

static const struct super_operations tinyfs_super_operations = {
	.alloc_inode		= tinyfs_alloc_inode,
	.free_inode		= tinyfs_free_inode,
	.write_inode		= tinyfs_write_inode,
	.sync_inode_metadata	= tinyfs_sync_inode_metadata,
	.evict_inode		= tinyfs_evict_inode,
	.put_super		= tinyfs_put_super,
	.statfs			= simple_statfs,
};

/* ---- mount ------------------------------------------------------------------------ */

static int tinyfs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	struct tinyfs_sb_info *sbi;
	struct inode *root;
	int err;

	sbi = kzalloc_obj(*sbi);
	if (!sbi)
		return -ENOMEM;
	mutex_init(&sbi->s_alloc_lock);
	sb->s_fs_info = sbi;

	err = -EINVAL;
	if (!sb_set_blocksize(sb, TINYFS_BLOCK_SIZE)) {
		errorf(fc, "tinyfs: the device does not support blocks of 4 KiB");
		goto fail_sbi;
	}
	err = -EIO;
	sbi->s_sbh = sb_bread(sb, 0);
	if (!sbi->s_sbh)
		goto fail_sbi;
	sbi->s_ts = (struct tinyfs_super_block *)sbi->s_sbh->b_data;
	err = tinyfs_check_super(sb, fc);
	if (err)
		goto fail_sbh;

	sb->s_magic = TINYFS_MAGIC;
	sb->s_op = &tinyfs_super_operations;
	sb->s_maxbytes = min_t(u64, TINYFS_MAX_SIZE, MAX_LFS_FILESIZE);
	sb->s_max_links = TINYFS_LINK_MAX;
	sb->s_time_gran = 1;
	super_set_uuid(sb, sbi->s_ts->s_uuid, sizeof(sbi->s_ts->s_uuid));

	err = tinyfs_load_bitmaps(sb);
	if (err)
		goto fail_sbh;
	root = tinyfs_iget(sb, TINYFS_ROOT_INO);
	if (IS_ERR(root)) {
		err = PTR_ERR(root);
		goto fail_bitmaps;
	}
	if (!S_ISDIR(root->i_mode)) {
		iput(root);
		err = -EFSCORRUPTED;
		goto fail_bitmaps;
	}
	if (!(le16_to_cpu(sbi->s_ts->s_state) & TINYFS_STATE_CLEAN))
		pr_warn("tinyfs (%s): not unmounted cleanly, run tinyfsck.py\n", sb->s_id);
	if (!sb_rdonly(sb)) {
		le32_add_cpu(&sbi->s_ts->s_mount_count, 1);
		err = tinyfs_write_super(sb, false);
		if (err) {
			iput(root);
			goto fail_bitmaps;
		}
	}
	sb->s_root = d_make_root(root);		/* consumes the reference, even on failure */
	if (sb->s_root)
		return 0;
	err = -ENOMEM;

fail_bitmaps:
	tinyfs_release_bitmaps(sb);
fail_sbh:
	brelse(sbi->s_sbh);
fail_sbi:
	sb->s_fs_info = NULL;
	kfree(sbi);
	return err;
}

static int tinyfs_get_tree(struct fs_context *fc)
{
	return get_tree_bdev(fc, tinyfs_fill_super);
}

static int tinyfs_reconfigure(struct fs_context *fc)
{
	return invalf(fc, "tinyfs: this step does not support remount");
}

static const struct fs_context_operations tinyfs_context_operations = {
	.get_tree	= tinyfs_get_tree,
	.reconfigure	= tinyfs_reconfigure,
};

static int tinyfs_init_fs_context(struct fs_context *fc)
{
	fc->ops = &tinyfs_context_operations;
	return 0;
}

static struct file_system_type tinyfs_type = {
	.owner			= THIS_MODULE,
	.name			= "tinyfs",
	.fs_flags		= FS_REQUIRES_DEV,
	.init_fs_context	= tinyfs_init_fs_context,
	.kill_sb		= kill_block_super,
};
MODULE_ALIAS_FS("tinyfs");

static int __init tinyfs_init(void)
{
	int err;

	tinyfs_inode_cache = kmem_cache_create("tinyfs_inode", sizeof(struct tinyfs_inode_info), 0,
					       SLAB_RECLAIM_ACCOUNT | SLAB_ACCOUNT, tinyfs_init_once);
	if (!tinyfs_inode_cache)
		return -ENOMEM;
	err = register_filesystem(&tinyfs_type);
	if (err)
		kmem_cache_destroy(tinyfs_inode_cache);
	return err;
}

static void __exit tinyfs_exit(void)
{
	unregister_filesystem(&tinyfs_type);
	rcu_barrier();			/* wait for the inodes that call_rcu() still frees */
	kmem_cache_destroy(tinyfs_inode_cache);
}

module_init(tinyfs_init);
module_exit(tinyfs_exit);
MODULE_DESCRIPTION("tinyfs, a small disk filesystem for teaching");
MODULE_LICENSE("GPL");
