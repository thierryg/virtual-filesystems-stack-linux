# Lab 05: solution

The solution is `emptyfs.c`. Test it with `sh labs/lab05/check.sh` in the lab VM.

## Points to check in your own code

- `register_filesystem()` can fail. Return its value from the init function.
- `fill_super()` sets `s_root` with `d_make_root()`, which also drops the inode on failure. After an error, do not free anything in `fill_super()`: `->kill_sb()` runs.
- `->kill_sb()` frees `s_fs_info` **after** `kill_anon_super()`, because `->show_options()` and the eviction of inodes may still use it before.
- An option parser returns the error of `fs_parse()` unchanged. `-ENOPARAM` lets the VFS handle `source`.

## Answers

1. The type does not set `FS_REQUIRES_DEV`. `filesystems_proc_show()` in `fs/filesystems.c` then prints `nodev`. The flag is information for user space: `mount` and `blkid` skip such types when they guess the type of a device.
2. `lookup_open()` in `fs/namei.c` returns `EACCES` when `->create` is NULL, and `vfs_mkdir()` returns `EPERM` when `->mkdir` is NULL. `simple_dir_inode_operations` has only `->lookup`. No line of emptyfs is involved.
3. They are different: `st_dev` differs. `get_tree_nodev()` creates a new superblock for each mount. With `get_tree_single()`, both mounts show the same superblock, and the options of the second mount are not used.
4. The command succeeds and the mode does not change. A remount creates a new `fs_context`, which parses `mode=711` into its own structure. emptyfs has no `->reconfigure()`, so `reconfigure_super()` in `fs/super.c` changes only the generic flags, and the parsed value is freed with the context. A real filesystem implements `->reconfigure()`, or refuses the option there.
5. Before a superblock exists, the context owns the structure, and `->free()` releases it. `sget_fc()` moves the pointer to `sb->s_fs_info` and clears `fc->s_fs_info`. From then on, `->kill_sb()` releases it, also when `fill_super()` fails.
