// SPDX-License-Identifier: GPL-2.0-only
/*
 * memofs - short memos in memory, one per file, and a "stats" file that lists them.
 *
 *	mount -t memofs none /mnt
 *	echo "check the gasket" > /mnt/pump
 *	cat /mnt/stats
 *
 * It teaches three rules that every filesystem follows, and which tool finds a mistake:
 *   - a buffer has room for everything that is stored in it          (KASAN)
 *   - private data lives as long as the inode, not as the name       (KASAN)
 *   - nested locks are always taken in the same order                (lockdep)
 */
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define MEMOFS_MAGIC	0x4d454d4f	/* "MEMO" */
#define MEMO_MAX	64		/* bytes in one memo */

struct memofs_sb {
	struct mutex lock;		/* protects memos and count */
	struct list_head memos;		/* last changed first */
	unsigned int count;
};

struct memo {
	struct list_head link;		/* in memofs_sb.memos */
	struct mutex lock;		/* protects text and len */
	size_t len;
	char *text;			/* NUL-terminated, for the stats file */
};

/*
 * Lock order: memofs_sb.lock, then memo.lock. A task that holds memo.lock must not take
 * memofs_sb.lock.
 */

static struct memofs_sb *memofs_sb(struct inode *inode)
{
	return inode->i_sb->s_fs_info;
}

/* Take a memo off the list and free it. */
static void memofs_free_memo(struct inode *inode)
{
	struct memofs_sb *nsb = memofs_sb(inode);
	struct memo *memo = inode->i_private;

	if (!memo)
		return;
	mutex_lock(&nsb->lock);
	list_del(&memo->link);
	nsb->count--;
	mutex_unlock(&nsb->lock);

	inode->i_private = NULL;
	kfree(memo->text);
	kfree(memo);
}

/* Notes */

static int memofs_open(struct inode *inode, struct file *file)
{
	file->private_data = inode->i_private;
	return 0;
}

static ssize_t memofs_read(struct file *file, char __user *buf, size_t size, loff_t *pos)
{
	struct memo *memo = file->private_data;
	char copy[MEMO_MAX];
	size_t len;

	/* No access to user memory under the lock: a page fault can sleep and take locks. */
	mutex_lock(&memo->lock);
	len = memo->len;
	memcpy(copy, memo->text, len);
	mutex_unlock(&memo->lock);
	return simple_read_from_buffer(buf, size, pos, copy, len);
}

static ssize_t memofs_write(struct file *file, const char __user *buf, size_t size, loff_t *pos)
{
	struct inode *inode = file_inode(file);
	struct memofs_sb *nsb = memofs_sb(inode);
	struct memo *memo = file->private_data;
	char copy[MEMO_MAX];
	ssize_t ret;
	loff_t at;

	size = min_t(size_t, size, MEMO_MAX);
	if (copy_from_user(copy, buf, size))
		return -EFAULT;

	mutex_lock(&memo->lock);
	at = file->f_flags & O_APPEND ? memo->len : *pos;
	ret = -EINVAL;				/* no holes */
	if (at > memo->len)
		goto unlock;
	ret = -EFBIG;
	if (at == MEMO_MAX && size)
		goto unlock;
	ret = min_t(size_t, size, MEMO_MAX - at);
	memcpy(memo->text + at, copy, ret);
	if (at + ret > memo->len) {
		memo->len = at + ret;
		memo->text[memo->len] = '\0';
		i_size_write(inode, memo->len);
	}
	*pos = at + ret;
	inode_set_mtime_to_ts(inode, inode_set_ctime_current(inode));
unlock:
	mutex_unlock(&memo->lock);
	if (ret > 0) {
		/* After memo->lock is released: the stats file takes them in the other order. */
		mutex_lock(&nsb->lock);
		list_move(&memo->link, &nsb->memos);
		mutex_unlock(&nsb->lock);
	}
	return ret;
}

static const struct file_operations memofs_file_fops = {
	.owner	= THIS_MODULE,
	.open	= memofs_open,
	.read	= memofs_read,
	.write	= memofs_write,
	.llseek	= default_llseek,
};

/* A memo can only become shorter: O_TRUNC, truncate(). */
static int memofs_setattr(const struct mnt_idmap *idmap, struct dentry *dentry,
			  struct iattr *attr)
{
	struct inode *inode = d_inode(dentry);
	struct memo *memo = inode->i_private;
	int err = setattr_prepare(idmap, dentry, attr);

	if (err)
		return err;
	if (attr->ia_valid & ATTR_SIZE) {
		mutex_lock(&memo->lock);
		if (attr->ia_size > memo->len) {
			err = -EINVAL;
		} else {
			memo->len = attr->ia_size;
			memo->text[memo->len] = '\0';
			i_size_write(inode, memo->len);
		}
		mutex_unlock(&memo->lock);
		if (err)
			return err;
	}
	setattr_copy(idmap, inode, attr);
	return 0;
}

static const struct inode_operations memofs_file_iops = {
	.setattr	= memofs_setattr,
	.getattr	= simple_getattr,
};

/* The stats file */

static int memofs_stats_show(struct seq_file *m, void *v)
{
	struct memofs_sb *nsb = m->private;
	struct memo *memo;

	mutex_lock(&nsb->lock);
	seq_printf(m, "memos: %u\n", nsb->count);
	list_for_each_entry(memo, &nsb->memos, link) {
		mutex_lock(&memo->lock);
		seq_printf(m, "%zu ", memo->len);
		seq_escape(m, memo->text, "\n\\");
		seq_putc(m, '\n');
		mutex_unlock(&memo->lock);
	}
	mutex_unlock(&nsb->lock);
	return 0;
}

static int memofs_stats_open(struct inode *inode, struct file *file)
{
	return single_open(file, memofs_stats_show, memofs_sb(inode));
}

static const struct file_operations memofs_stats_fops = {
	.owner		= THIS_MODULE,
	.open		= memofs_stats_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

/* Names */

static struct inode *memofs_new_inode(struct super_block *sb, const struct inode *dir,
				      umode_t mode)
{
	struct inode *inode = new_inode(sb);

	if (!inode)
		return NULL;
	inode->i_ino = get_next_ino();
	inode_init_owner(&nop_mnt_idmap, inode, dir, mode);
	simple_inode_init_ts(inode);
	return inode;
}

static int memofs_create(const struct mnt_idmap *idmap, struct inode *dir,
			 struct dentry *dentry, umode_t mode)
{
	struct memofs_sb *nsb = memofs_sb(dir);
	struct inode *inode;
	struct memo *memo;

	memo = kzalloc_obj(*memo);
	if (!memo)
		return -ENOMEM;
	memo->text = kzalloc(MEMO_MAX + 1, GFP_KERNEL);	/* and the NUL */
	inode = memo->text ? memofs_new_inode(dir->i_sb, dir, mode | S_IFREG) : NULL;
	if (!inode) {
		kfree(memo->text);
		kfree(memo);
		return -ENOMEM;
	}
	mutex_init(&memo->lock);
	inode->i_private = memo;
	inode->i_op = &memofs_file_iops;
	inode->i_fop = &memofs_file_fops;

	mutex_lock(&nsb->lock);
	list_add(&memo->link, &nsb->memos);
	nsb->count++;
	mutex_unlock(&nsb->lock);

	d_make_persistent(dentry, inode);
	inode_set_mtime_to_ts(dir, inode_set_ctime_current(dir));
	return 0;
}

static int memofs_unlink(struct inode *dir, struct dentry *dentry)
{
	if (!d_inode(dentry)->i_private)
		return -EPERM;		/* the stats file */
	/* An open file can still use the memo: memofs_evict_inode() frees it. */
	return simple_unlink(dir, dentry);
}

static const struct inode_operations memofs_dir_iops = {
	.lookup	= simple_lookup,
	.create	= memofs_create,
	.unlink	= memofs_unlink,
};

/* Superblock */

static void memofs_evict_inode(struct inode *inode)
{
	truncate_inode_pages_final(&inode->i_data);
	clear_inode(inode);
	memofs_free_memo(inode);
}

static const struct super_operations memofs_super_ops = {
	.statfs		= simple_statfs,
	.drop_inode	= inode_just_drop,
	.evict_inode	= memofs_evict_inode,
};

static int memofs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	struct dentry *dentry;
	struct inode *inode;

	sb->s_maxbytes = MEMO_MAX;
	sb->s_blocksize = PAGE_SIZE;
	sb->s_blocksize_bits = PAGE_SHIFT;
	sb->s_magic = MEMOFS_MAGIC;
	sb->s_op = &memofs_super_ops;
	sb->s_time_gran = 1;

	inode = memofs_new_inode(sb, NULL, S_IFDIR | 0755);
	if (!inode)
		return -ENOMEM;
	inode->i_op = &memofs_dir_iops;
	inode->i_fop = &simple_dir_operations;
	set_nlink(inode, 2);
	sb->s_root = d_make_root(inode);
	if (!sb->s_root)
		return -ENOMEM;

	dentry = d_alloc_name(sb->s_root, "stats");
	if (!dentry)
		return -ENOMEM;
	inode = memofs_new_inode(sb, NULL, S_IFREG | 0444);
	if (inode) {
		inode->i_fop = &memofs_stats_fops;
		d_make_persistent(dentry, inode);
	}
	dput(dentry);
	return inode ? 0 : -ENOMEM;
}

static int memofs_get_tree(struct fs_context *fc)
{
	return get_tree_nodev(fc, memofs_fill_super);
}

static void memofs_free_fc(struct fs_context *fc)
{
	kfree(fc->s_fs_info);
}

static const struct fs_context_operations memofs_context_ops = {
	.get_tree	= memofs_get_tree,
	.free		= memofs_free_fc,
};

static int memofs_init_fs_context(struct fs_context *fc)
{
	struct memofs_sb *nsb = kzalloc_obj(*nsb);

	if (!nsb)
		return -ENOMEM;
	mutex_init(&nsb->lock);
	INIT_LIST_HEAD(&nsb->memos);
	fc->s_fs_info = nsb;
	fc->ops = &memofs_context_ops;
	return 0;
}

static void memofs_kill_sb(struct super_block *sb)
{
	struct memofs_sb *nsb = sb->s_fs_info;

	kill_anon_super(sb);		/* evicts the inodes, which still use nsb */
	kfree(nsb);
}

static struct file_system_type memofs_type = {
	.owner			= THIS_MODULE,
	.name			= "memofs",
	.init_fs_context	= memofs_init_fs_context,
	.kill_sb		= memofs_kill_sb,
};
MODULE_ALIAS_FS("memofs");

static int __init memofs_init(void)
{
	return register_filesystem(&memofs_type);
}

static void __exit memofs_exit(void)
{
	unregister_filesystem(&memofs_type);
}

module_init(memofs_init);
module_exit(memofs_exit);

MODULE_AUTHOR("Linux VFS course");
MODULE_DESCRIPTION("memofs: memos in memory, for a debugging lab");
MODULE_LICENSE("GPL");
