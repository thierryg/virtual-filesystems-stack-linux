// SPDX-License-Identifier: GPL-2.0-only
/*
 * emptyfs - the smallest filesystem that can be mounted: one empty directory.
 *
 * What this file teaches (Linux 7.4):
 *   - registration: struct file_system_type and /proc/filesystems
 *   - the mount path: init_fs_context -> parse_param -> get_tree -> fill_super
 *   - who owns s_fs_info before and after the superblock exists
 *   - how much of a filesystem libfs already provides
 *
 *   mount -t emptyfs [-o mode=700] none /mnt/empty
 */
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/fs_parser.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <linux/slab.h>

#define EMPTYFS_MAGIC		0x454d5054	/* "EMPT" */
#define EMPTYFS_DEFAULT_MODE	0755

/* Options of one mount. The fs_context owns it, then the superblock does. */
struct emptyfs_info {
	umode_t mode;
};

/* ---- Superblock ---------------------------------------------------------- */

static int emptyfs_show_options(struct seq_file *m, struct dentry *root)
{
	struct emptyfs_info *info = root->d_sb->s_fs_info;

	if (info->mode != EMPTYFS_DEFAULT_MODE)
		seq_printf(m, ",mode=%o", info->mode);
	return 0;
}

static const struct super_operations emptyfs_super_ops = {
	.statfs		= simple_statfs,
	.show_options	= emptyfs_show_options,
};

/* Called once, for a new superblock, with s_umount held for writing. */
static int emptyfs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	struct emptyfs_info *info = sb->s_fs_info;
	struct inode *root;

	sb->s_magic = EMPTYFS_MAGIC;
	sb->s_op = &emptyfs_super_ops;
	sb->s_blocksize = PAGE_SIZE;
	sb->s_blocksize_bits = PAGE_SHIFT;
	sb->s_maxbytes = MAX_LFS_FILESIZE;
	sb->s_time_gran = 1;

	root = new_inode(sb);
	if (!root)
		return -ENOMEM;
	root->i_ino = 1;
	root->i_mode = S_IFDIR | info->mode;
	set_nlink(root, 2);
	simple_inode_init_ts(root);
	/* Only ->lookup is set: every method that creates something is absent. */
	root->i_op = &simple_dir_inode_operations;
	root->i_fop = &simple_dir_operations;

	/* d_make_root() drops the inode when it fails. */
	sb->s_root = d_make_root(root);
	return sb->s_root ? 0 : -ENOMEM;
}

static void emptyfs_kill_sb(struct super_block *sb)
{
	kill_anon_super(sb);		/* evicts dentries and inodes first */
	kfree(sb->s_fs_info);
}

/* ---- Mount context ------------------------------------------------------- */

enum { Opt_mode };

static const struct fs_parameter_spec emptyfs_parameters[] = {
	fsparam_u32oct("mode", Opt_mode),
	{}
};

static int emptyfs_parse_param(struct fs_context *fc, struct fs_parameter *param)
{
	struct emptyfs_info *info = fc->s_fs_info;
	struct fs_parse_result result;
	int opt;

	/* -ENOPARAM lets the VFS try "source", then report an unknown option. */
	opt = fs_parse(fc, emptyfs_parameters, param, &result);
	if (opt < 0)
		return opt;

	if (result.uint_32 & ~0777)
		return invalfc(fc, "mode must be at most 0777");
	info->mode = result.uint_32;
	return 0;
}

static int emptyfs_get_tree(struct fs_context *fc)
{
	/* No device and no sharing: every mount gets its own superblock. */
	return get_tree_nodev(fc, emptyfs_fill_super);
}

/* sget_fc() clears fc->s_fs_info once a superblock owns it: then this frees NULL. */
static void emptyfs_free_fc(struct fs_context *fc)
{
	kfree(fc->s_fs_info);
}

static const struct fs_context_operations emptyfs_context_ops = {
	.parse_param	= emptyfs_parse_param,
	.get_tree	= emptyfs_get_tree,
	.free		= emptyfs_free_fc,
};

static int emptyfs_init_fs_context(struct fs_context *fc)
{
	struct emptyfs_info *info = kzalloc_obj(*info, GFP_KERNEL);

	if (!info)
		return -ENOMEM;
	info->mode = EMPTYFS_DEFAULT_MODE;
	fc->s_fs_info = info;
	fc->ops = &emptyfs_context_ops;
	return 0;
}

/* ---- Registration -------------------------------------------------------- */

static struct file_system_type emptyfs_type = {
	.owner			= THIS_MODULE,
	.name			= "emptyfs",
	.init_fs_context	= emptyfs_init_fs_context,
	.parameters		= emptyfs_parameters,
	.kill_sb		= emptyfs_kill_sb,
	/* no FS_REQUIRES_DEV: /proc/filesystems shows "nodev" */
};
MODULE_ALIAS_FS("emptyfs");

static int __init emptyfs_init(void)
{
	return register_filesystem(&emptyfs_type);
}

static void __exit emptyfs_exit(void)
{
	/* No mount can exist here: each superblock pins the module. */
	unregister_filesystem(&emptyfs_type);
}

module_init(emptyfs_init);
module_exit(emptyfs_exit);

MODULE_DESCRIPTION("Teaching filesystem: one empty directory");
MODULE_LICENSE("GPL");
