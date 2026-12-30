// SPDX-License-Identifier: GPL-2.0-only
/*
 * namei.c - lookup, the only operation on names in this step.
 *
 * What it teaches: how a filesystem answers "this name leads to this inode", and how it
 * says that a name does not exist.
 */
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

const struct inode_operations tinyfs_dir_inode_operations = {
	.lookup		= tinyfs_lookup,
};
