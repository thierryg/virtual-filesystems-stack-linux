// SPDX-License-Identifier: GPL-2.0-only
/*
 * super.c - mount, remount, statistics, and unmount of tinyfs.
 *
 * What it teaches: the mount API (struct fs_context), the validation of an untrusted
 * super block, and the order of writes that makes a "clean" flag trustworthy.
 */
#include <linux/blkdev.h>
#include <linux/fs_context.h>
#include <linux/fs_parser.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <linux/statfs.h>

#include "tinyfs.h"

static struct kmem_cache *tinyfs_inode_cache;

/* Report corruption, record it on disk, and apply the errors= policy. */
void tinyfs_error(struct super_block *sb, const char *fmt, ...)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	struct va_format vaf;
	va_list args;

	va_start(args, fmt);
	vaf.fmt = fmt;
	vaf.va = &args;
	pr_err_ratelimited("tinyfs (%s): %pV\n", sb->s_id, &vaf);
	va_end(args);

	if (sb_rdonly(sb))
		return;
	WRITE_ONCE(sbi->s_corrupted, true);	/* tinyfs_write_super() stores the flag */
	if (sbi->s_errors == TINYFS_ERRORS_RO) {
		pr_err("tinyfs (%s): now read-only\n", sb->s_id);
		sb->s_flags |= SB_RDONLY;
	}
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

/* sync(2), syncfs(2), and the beginning of a remount or an unmount */
static int tinyfs_sync_fs(struct super_block *sb, int wait)
{
	int err;

	if (sb_rdonly(sb) || !wait)
		return 0;
	err = sync_blockdev(sb->s_bdev);
	if (!err)
		err = tinyfs_write_super(sb, false);
	if (!err)
		err = blkdev_issue_flush(sb->s_bdev);
	return err;
}

/* All inodes are gone, and the VFS has written the dirty ones. */
static void tinyfs_put_super(struct super_block *sb)
{
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);

	if (!sb_rdonly(sb)) {
		if (tinyfs_mark_clean(sb))
			pr_err("tinyfs (%s): the clean flag was not written\n", sb->s_id);
	} else if (READ_ONCE(sbi->s_corrupted)) {
		tinyfs_write_super(sb, false);	/* errors=remount-ro: keep the error flag */
	}
	tinyfs_release_bitmaps(sb);
	brelse(sbi->s_sbh);
	kfree(sbi);
	sb->s_fs_info = NULL;
}

static int tinyfs_statfs(struct dentry *dentry, struct kstatfs *buf)
{
	struct super_block *sb = dentry->d_sb;
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);

	buf->f_type = TINYFS_MAGIC;
	buf->f_bsize = TINYFS_BLOCK_SIZE;
	buf->f_blocks = sbi->s_blocks_count - sbi->s_layout.data_start;
	buf->f_files = sbi->s_inodes_count - 1;		/* number 0 is reserved */
	buf->f_namelen = TINYFS_NAME_LEN;
	buf->f_fsid = uuid_to_fsid(sbi->s_ts->s_uuid);
	mutex_lock(&sbi->s_alloc_lock);
	buf->f_bfree = sbi->s_free_blocks;
	buf->f_bavail = sbi->s_free_blocks;
	buf->f_ffree = sbi->s_free_inodes;
	mutex_unlock(&sbi->s_alloc_lock);
	return 0;
}

static int tinyfs_show_options(struct seq_file *seq, struct dentry *root)
{
	if (TINYFS_SB(root->d_sb)->s_errors == TINYFS_ERRORS_RO)
		seq_puts(seq, ",errors=remount-ro");
	return 0;
}

/*
 * fsfreeze and device mapper snapshots. The VFS has stopped the writers and called sync_fs()
 * before: what is on the disk now is a complete filesystem.
 */
static int tinyfs_freeze_fs(struct super_block *sb)
{
	return tinyfs_mark_clean(sb);
}

static int tinyfs_unfreeze_fs(struct super_block *sb)
{
	return tinyfs_write_super(sb, false);
}

static const struct super_operations tinyfs_super_operations = {
	.alloc_inode		= tinyfs_alloc_inode,
	.free_inode		= tinyfs_free_inode,
	.write_inode		= tinyfs_write_inode,
	.sync_inode_metadata	= tinyfs_sync_inode_metadata,
	.evict_inode		= tinyfs_evict_inode,
	.put_super		= tinyfs_put_super,
	.sync_fs		= tinyfs_sync_fs,
	.freeze_fs		= tinyfs_freeze_fs,
	.unfreeze_fs		= tinyfs_unfreeze_fs,
	.statfs			= tinyfs_statfs,
	.show_options		= tinyfs_show_options,
};

/* ---- mount ------------------------------------------------------------------------ */

struct tinyfs_fs_context {
	enum tinyfs_errors errors;
};

enum { Opt_errors };

static const struct constant_table tinyfs_param_errors[] = {
	{ "continue",	TINYFS_ERRORS_CONTINUE },
	{ "remount-ro",	TINYFS_ERRORS_RO },
	{}
};

static const struct fs_parameter_spec tinyfs_param_spec[] = {
	fsparam_enum("errors", Opt_errors, tinyfs_param_errors),
	{}
};

static int tinyfs_parse_param(struct fs_context *fc, struct fs_parameter *param)
{
	struct tinyfs_fs_context *ctx = fc->fs_private;
	struct fs_parse_result result;
	int opt = fs_parse(fc, tinyfs_param_spec, param, &result);

	if (opt < 0)
		return opt;
	ctx->errors = result.uint_32;		/* Opt_errors is the only option */
	return 0;
}

static int tinyfs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	struct tinyfs_fs_context *ctx = fc->fs_private;
	struct tinyfs_sb_info *sbi;
	struct inode *root;
	int err;

	sbi = kzalloc_obj(*sbi);
	if (!sbi)
		return -ENOMEM;
	mutex_init(&sbi->s_alloc_lock);
	sbi->s_errors = ctx->errors;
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

/* mount -o remount: the VFS applies SB_RDONLY after a successful return. */
static int tinyfs_reconfigure(struct fs_context *fc)
{
	struct tinyfs_fs_context *ctx = fc->fs_private;
	struct super_block *sb = fc->root->d_sb;
	struct tinyfs_sb_info *sbi = TINYFS_SB(sb);
	bool ro = fc->sb_flags & SB_RDONLY;
	int err = 0;

	sync_filesystem(sb);
	if (ro && !sb_rdonly(sb)) {
		err = tinyfs_mark_clean(sb);
	} else if (!ro && sb_rdonly(sb)) {
		if (READ_ONCE(sbi->s_corrupted))
			return invalf(fc, "tinyfs: errors were found, unmount and check first");
		err = tinyfs_write_super(sb, false);
	}
	if (!err)
		sbi->s_errors = ctx->errors;
	return err;
}

static void tinyfs_free_fc(struct fs_context *fc)
{
	kfree(fc->fs_private);
}

static const struct fs_context_operations tinyfs_context_operations = {
	.parse_param	= tinyfs_parse_param,
	.get_tree	= tinyfs_get_tree,
	.reconfigure	= tinyfs_reconfigure,
	.free		= tinyfs_free_fc,
};

static int tinyfs_init_fs_context(struct fs_context *fc)
{
	struct tinyfs_fs_context *ctx = kzalloc_obj(*ctx);

	if (!ctx)
		return -ENOMEM;
	if (fc->purpose == FS_CONTEXT_FOR_RECONFIGURE)	/* keep what is not mentioned */
		ctx->errors = TINYFS_SB(fc->root->d_sb)->s_errors;
	fc->fs_private = ctx;
	fc->ops = &tinyfs_context_operations;
	return 0;
}

static struct file_system_type tinyfs_type = {
	.owner			= THIS_MODULE,
	.name			= "tinyfs",
	.fs_flags		= FS_REQUIRES_DEV,
	.init_fs_context	= tinyfs_init_fs_context,
	.parameters		= tinyfs_param_spec,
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
