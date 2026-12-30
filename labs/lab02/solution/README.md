# Lab 02: answers

`holder.c` in this directory is the complete program.

1. `f_ref` of the `struct file`. The inode count did not change: there is still one open file, so one path, one dentry, one inode reference.
2. `EBUSY`. The `struct file` holds a reference on the mount through `f_path.mnt`. The dentry in the same path holds the inode.
3. ext4 has put the inode on its orphan list, on disk, in the transaction of the `unlink()`. The next mount reads the list and frees these inodes. See module 13.
4. At `munmap()` or at the end of the process: the memory mapping (`vm_area_struct`) holds a reference on the `struct file`. Closing the descriptor is not enough.

To give a name to a file that never had one, open the directory with `O_TMPFILE | O_WRONLY`, write, then call `linkat(AT_FDCWD, "/proc/self/fd/N", dir, "name", AT_SYMLINK_FOLLOW)`. With `O_EXCL` this is refused.
