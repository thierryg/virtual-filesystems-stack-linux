// SPDX-License-Identifier: GPL-2.0-only
/*
 * hellofs - the filesystem of src/01-hellofs-fuse, as a kernel module.
 *
 * It teaches the smallest complete filesystem on 7.4 interfaces: fs_context option
 * parsing, get_tree_nodev(), a superblock whose tree is built once at mount time,
 * and libfs for everything else.
 *
 *	mount -t hellofs -o who=VFS none /mnt
 *	cat /mnt/hello
 *
 * Compare each function with its FUSE counterpart: getattr and readdir disappear,
 * because the dentry cache and libfs answer them.
 */
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/fs_parser.h>
#include <linux/module.h>
#include <linux/pagemap.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/statfs.h>

#define HELLOFS_MAGIC	0x48454c4f	/* "HELO" */
#define HELLOFS_WHO_MAX	96

struct hellofs_info {
	char who[HELLOFS_WHO_MAX + 1];
	char text[HELLOFS_WHO_MAX + 16];
	size_t len;
};

/* File data: the FUSE read() handler becomes one call to a libfs helper. */
static ssize_t hellofs_read(struct file *file, char __user *buf, size_t size, loff_t *pos)
{
	const struct hellofs_info *hi = file_inode(file)->i_sb->s_fs_info;

	return simple_read_from_buffer(buf, size, pos, hi->text, hi->len);
}

static const struct file_operations hellofs_file_fops = {
	.owner	= THIS_MODULE,
	.read	= hellofs_read,
	.llseek	= default_llseek,
};

static int hellofs_show_options(struct seq_file *m, struct dentry *root)
{
	const struct hellofs_info *hi = root->d_sb->s_fs_info;

	seq_show_option(m, "who", hi->who);
	return 0;
}

static const struct super_operations hellofs_super_ops = {
	.statfs		= simple_statfs,
	.show_options	= hellofs_show_options,
};

static struct inode *hellofs_new_inode(struct super_block *sb, u64 ino, umode_t mode)
{
	struct inode *inode = new_inode(sb);

	if (!inode)
		return NULL;
	inode->i_ino = ino;
	inode_init_owner(&nop_mnt_idmap, inode, NULL, mode);
	simple_inode_init_ts(inode);
	return inode;
}

/* Build the whole tree at mount time; it stays pinned in the dentry cache. */
static int hellofs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	struct hellofs_info *hi = sb->s_fs_info;
	struct dentry *dentry;
	struct inode *inode;

	sb->s_maxbytes = MAX_LFS_FILESIZE;
	sb->s_blocksize = PAGE_SIZE;
	sb->s_blocksize_bits = PAGE_SHIFT;
	sb->s_magic = HELLOFS_MAGIC;
	sb->s_op = &hellofs_super_ops;
	sb->s_time_gran = 1;

	hi->len = scnprintf(hi->text, sizeof(hi->text), "Hello, %s!\n", hi->who);

	inode = hellofs_new_inode(sb, 1, S_IFDIR | 0755);
	if (!inode)
		return -ENOMEM;
	inode->i_op = &simple_dir_inode_operations;
	inode->i_fop = &simple_dir_operations;
	set_nlink(inode, 2);
	sb->s_root = d_make_root(inode);	/* consumes the inode, even on failure */
	if (!sb->s_root)
		return -ENOMEM;

	dentry = d_alloc_name(sb->s_root, "hello");
	if (!dentry)
		return -ENOMEM;
	inode = hellofs_new_inode(sb, 2, S_IFREG | 0444);
	if (!inode) {
		dput(dentry);
		return -ENOMEM;
	}
	inode->i_fop = &hellofs_file_fops;
	inode->i_size = hi->len;
	d_make_persistent(dentry, inode);	/* takes its own dentry reference */
	dput(dentry);
	return 0;
}

enum { Opt_who };

static const struct fs_parameter_spec hellofs_parameters[] = {
	fsparam_string("who", Opt_who),
	{}
};

static int hellofs_parse_param(struct fs_context *fc, struct fs_parameter *param)
{
	struct hellofs_info *hi = fc->s_fs_info;
	struct fs_parse_result result;
	int opt = fs_parse(fc, hellofs_parameters, param, &result);

	if (opt < 0)
		return opt;		/* -ENOPARAM lets the VFS handle "source" */

	switch (opt) {
	case Opt_who:
		if (strscpy(hi->who, param->string) < 0)
			return invalfc(fc, "who is longer than %d bytes", HELLOFS_WHO_MAX);
		break;
	}
	return 0;
}

static int hellofs_get_tree(struct fs_context *fc)
{
	return get_tree_nodev(fc, hellofs_fill_super);
}

/* Only frees s_fs_info when no superblock took it: sget_fc() clears the pointer. */
static void hellofs_free_fc(struct fs_context *fc)
{
	kfree(fc->s_fs_info);
}

static const struct fs_context_operations hellofs_context_ops = {
	.parse_param	= hellofs_parse_param,
	.get_tree	= hellofs_get_tree,
	.free		= hellofs_free_fc,
};

static int hellofs_init_fs_context(struct fs_context *fc)
{
	struct hellofs_info *hi = kzalloc_obj(*hi);

	if (!hi)
		return -ENOMEM;
	strscpy(hi->who, "VFS");
	fc->s_fs_info = hi;
	fc->ops = &hellofs_context_ops;
	return 0;
}

static void hellofs_kill_sb(struct super_block *sb)
{
	struct hellofs_info *hi = sb->s_fs_info;

	kill_anon_super(sb);	/* evicts dentries and inodes: free private data after it */
	kfree(hi);
}

static struct file_system_type hellofs_type = {
	.owner			= THIS_MODULE,
	.name			= "hellofs",
	.init_fs_context	= hellofs_init_fs_context,
	.parameters		= hellofs_parameters,
	.kill_sb		= hellofs_kill_sb,
};
MODULE_ALIAS_FS("hellofs");

static int __init hellofs_init(void)
{
	return register_filesystem(&hellofs_type);
}

static void __exit hellofs_exit(void)
{
	unregister_filesystem(&hellofs_type);
}

module_init(hellofs_init);
module_exit(hellofs_exit);

MODULE_AUTHOR("Linux VFS course");
MODULE_DESCRIPTION("hellofs: a one-file filesystem based on libfs");
MODULE_LICENSE("GPL");
