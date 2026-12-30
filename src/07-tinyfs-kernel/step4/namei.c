// SPDX-License-Identifier: GPL-2.0-only
/*
 * namei.c - names: lookup, creation, removal, and rename.
 *
 * What it teaches: the VFS has checked permissions, and it holds i_rwsem of the
 * directories, so each method only changes entries and link counts, in an order that never
 * leaves a name without an inode.
 */
#include <linux/pagemap.h>

#include "tinyfs.h"

static struct dentry *tinyfs_lookup(struct inode *dir, struct dentry *dentry, unsigned int flags)
{
	struct inode *inode = NULL;
	loff_t pos;
	u32 ino;
	int err;

	if (dentry->d_name.len > TINYFS_NAME_LEN)
		return ERR_PTR(-ENAMETOOLONG);
	err = tinyfs_find_entry(dir, &dentry->d_name, &ino, &pos);
	if (!err)
		inode = tinyfs_iget(dir->i_sb, ino);
	else if (err != -ENOENT)
		return ERR_PTR(err);
	return d_splice_alias(inode, dentry);	/* NULL: a negative dentry; also takes errors */
}

/* Give a name to a new inode, or free it. */
static int tinyfs_add_new(struct inode *dir, struct dentry *dentry, struct inode *inode)
{
	int err = tinyfs_add_entry(dir, &dentry->d_name, inode);

	if (err) {
		clear_nlink(inode);
		mark_inode_dirty(inode);
		discard_new_inode(inode);	/* calls tinyfs_evict_inode() */
		return err;
	}
	d_instantiate_new(dentry, inode);
	return 0;
}

static int tinyfs_create(const struct mnt_idmap *idmap, struct inode *dir, struct dentry *dentry,
			 umode_t mode)
{
	struct inode *inode = tinyfs_new_inode(dir, mode);

	if (IS_ERR(inode))
		return PTR_ERR(inode);
	return tinyfs_add_new(dir, dentry, inode);
}

static int tinyfs_symlink(const struct mnt_idmap *idmap, struct inode *dir, struct dentry *dentry,
			  const char *target)
{
	size_t len = strlen(target);
	struct inode *inode;
	int err;

	if (len > TINYFS_SYMLINK_MAX)
		return -ENAMETOOLONG;
	inode = tinyfs_new_inode(dir, S_IFLNK | 0777);
	if (IS_ERR(inode))
		return PTR_ERR(inode);
	err = page_symlink(inode, target, len + 1);	/* stores len bytes */
	if (err) {
		clear_nlink(inode);
		discard_new_inode(inode);
		return err;
	}
	return tinyfs_add_new(dir, dentry, inode);
}

static struct dentry *tinyfs_mkdir(const struct mnt_idmap *idmap, struct inode *dir,
				   struct dentry *dentry, umode_t mode)
{
	struct inode *inode = tinyfs_new_inode(dir, S_IFDIR | mode);
	int err;

	if (IS_ERR(inode))
		return ERR_CAST(inode);
	set_nlink(inode, 2);
	err = tinyfs_add_new(dir, dentry, inode);
	if (!err)
		inode_inc_link_count(dir);	/* the ".." of the new directory */
	return ERR_PTR(err);
}

static int tinyfs_link(struct dentry *old, struct inode *dir, struct dentry *dentry)
{
	struct inode *inode = d_inode(old);
	int err;

	inode_set_ctime_current(inode);
	inode_inc_link_count(inode);
	err = tinyfs_add_entry(dir, &dentry->d_name, inode);
	if (err) {
		inode_dec_link_count(inode);
		return err;
	}
	ihold(inode);				/* the new dentry owns a reference */
	d_instantiate(dentry, inode);
	return 0;
}

/* Remove a name. The inode is freed at eviction, after the last close(). */
static int tinyfs_unlink(struct inode *dir, struct dentry *dentry)
{
	struct inode *inode = d_inode(dentry);
	loff_t pos;
	u32 ino;
	int err;

	if (!inode->i_nlink) {			/* more names than links: crafted image */
		tinyfs_error(dir->i_sb, "inode %llu: link count too low", inode->i_ino);
		return -EFSCORRUPTED;
	}
	err = tinyfs_find_entry(dir, &dentry->d_name, &ino, &pos);
	if (!err)
		err = tinyfs_set_entry(dir, pos, NULL);
	if (err)
		return err;
	inode_set_ctime_to_ts(inode, inode_get_ctime(dir));
	inode_dec_link_count(inode);
	return 0;
}

static int tinyfs_rmdir(struct inode *dir, struct dentry *dentry)
{
	struct inode *inode = d_inode(dentry);
	int err = tinyfs_empty_dir(inode);

	if (err <= 0)
		return err ? err : -ENOTEMPTY;
	if (dir->i_nlink <= 2 || inode->i_nlink != 2) {
		tinyfs_error(dir->i_sb, "directory %llu: wrong link count", inode->i_ino);
		return -EFSCORRUPTED;
	}
	err = tinyfs_unlink(dir, dentry);
	if (!err) {
		inode_dec_link_count(inode);	/* its own "." */
		inode_dec_link_count(dir);	/* its ".." */
	}
	return err;
}

/*
 * The VFS holds i_rwsem of both directories and of the inodes, has checked the types, and
 * has refused to move a directory below itself. The new name is written before the old one
 * is removed: a crash in between leaves two names, never none.
 */
static int tinyfs_rename(const struct mnt_idmap *idmap, struct inode *old_dir,
			 struct dentry *old_dentry, struct inode *new_dir,
			 struct dentry *new_dentry, unsigned int flags)
{
	struct inode *inode = d_inode(old_dentry), *target = d_inode(new_dentry);
	bool is_dir = S_ISDIR(inode->i_mode);
	loff_t old_pos, new_pos;
	u32 ino;
	int err;

	if (flags & ~RENAME_NOREPLACE)		/* the VFS does the NOREPLACE test */
		return -EINVAL;
	err = tinyfs_find_entry(old_dir, &old_dentry->d_name, &ino, &old_pos);
	if (err)
		return err;
	if (is_dir && old_dir->i_nlink <= 2) {
		tinyfs_error(old_dir->i_sb, "directory %llu: wrong link count", old_dir->i_ino);
		return -EFSCORRUPTED;
	}

	if (target) {
		if (is_dir) {
			err = tinyfs_empty_dir(target);
			if (err <= 0)
				return err ? err : -ENOTEMPTY;
		}
		if (is_dir ? target->i_nlink != 2 : !target->i_nlink) {
			tinyfs_error(target->i_sb, "inode %llu: wrong link count", target->i_ino);
			return -EFSCORRUPTED;
		}
		err = tinyfs_find_entry(new_dir, &new_dentry->d_name, &ino, &new_pos);
		if (!err)
			err = tinyfs_set_entry(new_dir, new_pos, inode);
	} else {
		err = tinyfs_add_entry(new_dir, &new_dentry->d_name, inode);
	}
	if (err)
		return err;
	err = tinyfs_set_entry(old_dir, old_pos, NULL);
	if (err) {
		tinyfs_error(old_dir->i_sb, "inode %llu has two names after a rename", inode->i_ino);
		return err;
	}

	inode_set_ctime_current(inode);
	mark_inode_dirty(inode);
	if (target) {
		inode_set_ctime_current(target);
		if (is_dir)
			drop_nlink(target);
		inode_dec_link_count(target);
	} else if (is_dir) {
		inode_inc_link_count(new_dir);
	}
	if (is_dir)
		inode_dec_link_count(old_dir);
	return 0;
}

const struct inode_operations tinyfs_dir_inode_operations = {
	.lookup		= tinyfs_lookup,
	.create		= tinyfs_create,
	.link		= tinyfs_link,
	.unlink		= tinyfs_unlink,
	.symlink	= tinyfs_symlink,
	.mkdir		= tinyfs_mkdir,
	.rmdir		= tinyfs_rmdir,
	.rename		= tinyfs_rename,
};
