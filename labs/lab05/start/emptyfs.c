// SPDX-License-Identifier: GPL-2.0-only
/*
 * emptyfs - starting point of Lab 05. It builds and loads, but registers nothing.
 *
 * Follow the TODO marks in order; the README explains how to test each step.
 */
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/fs_parser.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <linux/slab.h>

/*
 * TODO 2: the mount path.
 *   emptyfs_fill_super(sb, fc)      s_magic, s_op, s_blocksize, root inode, s_root
 *   emptyfs_get_tree(fc)            choose the right get_tree_*() helper
 *   emptyfs_init_fs_context(fc)     set fc->ops
 *
 * TODO 3: the option mode=<octal>.
 *   struct fs_parameter_spec, ->parse_param, fc->s_fs_info, ->free, ->show_options
 */
static int emptyfs_init_fs_context(struct fs_context *fc)
{
	return -EOPNOTSUPP;		/* TODO 2: replace */
}

static struct file_system_type emptyfs_type = {
	.owner			= THIS_MODULE,
	.name			= "emptyfs",
	.init_fs_context	= emptyfs_init_fs_context,
	.kill_sb		= kill_anon_super,
};

static int __init emptyfs_init(void)
{
	/* TODO 1: register emptyfs_type and return the result */
	pr_info("%s: not registered yet\n", emptyfs_type.name);
	return 0;
}

static void __exit emptyfs_exit(void)
{
	/* TODO 1: unregister it */
}

module_init(emptyfs_init);
module_exit(emptyfs_exit);

MODULE_DESCRIPTION("Teaching filesystem: one empty directory (start)");
MODULE_LICENSE("GPL");
