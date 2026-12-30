---
module: 05
title: The contract between the VFS and a filesystem
part: II
minutes: 90
slides: 20
labs: lab05
kernel: 7.4
---

## A filesystem is a name, a mount function, and a few tables

- The VFS calls a filesystem only through function pointers
- For each method, three questions decide whether the code is correct:
  1. Is it **required**, or is there a **default** when the pointer is NULL?
  2. Which **locks** does the caller hold?
  3. In which **context** does it run: may it sleep, may it start filesystem I/O?
- Much of the code already exists: libfs, `fs/buffer.c`, `fs/mpage.c`, `fs/iomap/`

By the end, you can read the tables of an unknown filesystem and name what it takes from the kernel.

::: notes
The reference for locks is Documentation/filesystems/locking.rst, but the callers in fs/ and mm/ have the last word. One example of drift in 7.4: the document speaks of s_vfs_rename_sem, while struct super_block has a mutex named s_vfs_rename_mutex. In this module, the word "default" means that the caller tests the pointer and does something useful when it is NULL. "Optional" means that the feature is absent, and "required" that the caller does not test the pointer, or that nothing works without it. Module 07 continues this path below the filesystem, down to the driver.
:::

## Five objects carry five operation tables

![D05-1. Each VFS object points to a table; the filesystem fills it with its own functions or with library functions](../diagrams/svg/D05-1-operation-tables.svg)

::: notes
The tables are const and shared by all objects of a kind. The pointers are set per object, so one filesystem uses several tables: ext4 has different inode_operations for regular files, directories, and symbolic links, and ext4_set_aops() in fs/ext4/inode.c selects one of five address_space_operations tables. The file table comes from inode->i_fop: do_dentry_open() in fs/open.c copies it to file->f_op at each open. The dentry table is the exception: a superblock default is installed with set_default_d_op() and copied when each dentry is allocated. Two more tables hang off the superblock: export_operations and the xattr handlers.
:::

## Registration puts a name in a list, nothing more

```c
static struct file_system_type emptyfs_type = {
	.owner			= THIS_MODULE,
	.name			= "emptyfs",
	.init_fs_context	= emptyfs_init_fs_context,	/* required */
	.parameters		= emptyfs_parameters,		/* optional */
	.kill_sb		= emptyfs_kill_sb,		/* required */
};
MODULE_ALIAS_FS("emptyfs");
```

- `register_filesystem()` returns `-EBUSY` for a duplicate name
- A mount of an unknown type calls `request_module("fs-<name>")`: the alias makes it work
- `fs_flags`: `FS_REQUIRES_DEV`, `FS_USERNS_MOUNT`, `FS_ALLOW_IDMAP`, `FS_LBS`

::: older
`.mount` was the alternative to `.init_fs_context` up to 6.18. Linux 7.0 removed it.
:::

::: notes
The code is from labs/lab05/solution/emptyfs.c. register_filesystem() and get_fs_type() are in fs/filesystems.c. Neither checks init_fs_context: alloc_fs_context() in fs/fs_context.c calls it without a test, so a NULL pointer is an oops at the first mount, not an error at registration. The name must not contain a dot, because the dot separates a subtype, as in fuse.sshfs; registration has a BUG_ON() for it. FS_REQUIRES_DEV has one visible effect: without it, /proc/filesystems prints nodev. It does not make the mount path open a device; get_tree_bdev() does that. The owner field pins the module while an fs_context or a superblock exists.
:::

## fs_context splits a mount into steps that can fail cleanly

| Step | Callback | Status | Locks and context |
|---|---|---|---|
| Create | `init_fs_context` | Required | None; may sleep |
| One option | `parse_param` | Default: accepts only `source` | `fc->uapi_mutex` |
| All options, `mount(2)` | `parse_monolithic` | Default: splits at commas | None |
| Superblock | `get_tree` | Required | None on entry; returns with `s_umount` held |
| Fill it | `fill_super` (an argument) | Required by the helpers | `s_umount` exclusive |
| Remount | `reconfigure` | Optional | `s_umount` exclusive |
| End | `free` | Optional | None |

`fc->s_fs_info` belongs to the context until `sget_fc()` moves it to the superblock.

::: notes
The structure is fs_context_operations in include/linux/fs_context.h. fsopen() users take uapi_mutex in fs/fsopen.c; the mount(2) path owns the context alone. vfs_parse_fs_param() tries superblock flags, then the security module, then parse_param, then vfs_parse_fs_param_source(). A parse_param that returns -ENOPARAM keeps that chain alive. Without reconfigure, reconfigure_super() still changes the read-only flag and silently ignores the filesystem's own options, so implement it or reject them. Ownership is the classic leak: sget_fc() clears fc->s_fs_info after success, so ->free() then releases NULL, and ->kill_sb() must free the structure. get_tree() must set fc->root; vfs_get_tree() calls BUG() otherwise.
:::

## The get_tree helper decides when two mounts share a superblock

| Helper | Same superblock when | Used by |
|---|---|---|
| `get_tree_bdev()` | The device number is the same | ext4, XFS |
| `get_tree_nodev()` | Never | ramfs, overlayfs |
| `get_tree_single()` | Always | debugfs, tracefs, configfs |
| `get_tree_keyed()` | The key is the same | nfsd, mqueue |
| `sget_fc()` with your own test | You decide | NFS, Btrfs |

- Block filesystems end with `kill_block_super()`, the others with `kill_anon_super()`
- `get_tree_bdev()` also opens the device with the superblock as exclusive **holder**

::: warning
With a shared superblock, `fill_super()` does not run, so the options of the second mount are not applied.
:::

::: notes
All helpers are in fs/super.c. get_tree_bdev_flags() calls sget_dev(), then setup_bdev_super(), which opens the device with fs_bdev_file_open_by_dev(), sets s_bdev, s_bdi and the block size, and refuses a frozen device. If the superblock exists with another read-only state, the mount fails with EBUSY. The keyed helper stores the key in s_fs_info: nfsd uses the network namespace, so each namespace sees its own instance. For the last row, compare nfs_get_tree_common() and the Btrfs mount code: both call sget_fc() with a comparison function, NFS to compare server and options. A program can ask for a new superblock or an error with FSCONFIG_CMD_CREATE_EXCL; fc->exclusive carries that request.
:::

## super_operations: every pointer may be NULL, few should be

| Method | When NULL | `s_umount` | Notes |
|---|---|---|---|
| `alloc_inode`, `free_inode` | Generic slab | – | `free_inode`: RCU callback, no sleep |
| `write_inode` | Never written | – | Writeback worker, `sync()` |
| `evict_inode` | `truncate_inode_pages_final()` | – | Last reference; also reclaim |
| `put_super` | Nothing | Exclusive | Unmount |
| `sync_fs` | Device cache only | Held | Called twice: `wait` 0, then 1 |
| `freeze_fs`, `unfreeze_fs` | No `FIFREEZE` | Exclusive | No writer is active |
| `statfs` | `-ENOSYS` | Mostly none | Use `simple_statfs()` |
| `show_options` | No own options | None | Under `namespace_sem` |

::: notes
alloc_inode() embeds struct inode in a larger structure, and container_of() gets back. If you provide alloc_inode, you must provide free_inode or destroy_inode. evict_inode replaces the default, so it must itself call truncate_inode_pages_final() and clear_inode(): see evict() in fs/inode.c. drop_inode runs under inode->i_lock and must not sleep; inode_just_drop() keeps nothing in the cache. dirty_inode is where ext4 starts a transaction. sync_inode_metadata is new compared with 6.18-era code: sync_inode_metadata() in fs/fs-writeback.c calls it when present. statfs has s_umount shared when it comes from ustat(2) only. sync_filesystem() in fs/sync.c shows the double call and the final sync_blockdev().
:::

## inode_operations: a missing method means a clear error

| Method | When NULL | `i_rwsem` of the directory |
|---|---|---|
| `lookup` | Required for a directory | Shared or exclusive |
| `create` | `-EACCES` | Exclusive |
| `mkdir`, `mknod`, `symlink` | `-EPERM` | Exclusive |
| `link`, `unlink`, `rmdir` | `-EPERM` | Exclusive, and the target |
| `rename` | `-EPERM` | Exclusive on both parents |
| `atomic_open` | `lookup` + `create` | Shared or exclusive |
| `tmpfile` | `-EOPNOTSUPP` | None |

::: older
In 6.12, `mkdir` returned an `int`; in 6.18 it returns a `struct dentry *`.
:::

::: notes
All these methods may sleep, and permissions are checked before the call. lookup and atomic_open get the lock exclusive when O_CREAT may create the name. The errors are in the vfs_*() functions of fs/namei.c. Lab 05 shows both messages: touch gives "Permission denied", mkdir "Operation not permitted". The directory lock means that a filesystem needs no lock of its own against two creators in one directory. It does need one for structures shared by directories, such as an allocation bitmap. A lookup under the shared lock can run in parallel with other lookups in the same directory, for different names. A cross-directory rename also takes s_vfs_rename_mutex, so the tree cannot change shape during the ancestor check.
:::

## Attribute methods have good defaults

| Method | Default when NULL | `i_rwsem` of the inode |
|---|---|---|
| `permission` | `generic_permission()` | None; may run in RCU walk |
| `getattr` | `generic_fillattr()` | None |
| `setattr` | `simple_setattr()` | Exclusive |
| `update_time` | `generic_update_time()` | None |
| `get_link` | Required for a symbolic link | None; may run in RCU walk |
| `listxattr` | Security labels only | None |
| `fiemap` | `-EOPNOTSUPP` | None |

::: warning
In RCU walk, `permission` gets `MAY_NOT_BLOCK` and `get_link` gets a NULL dentry. If you cannot answer without sleeping, return `-ECHILD`: the VFS retries in reference walk.
:::

::: notes
Callers: do_inode_permission() in fs/namei.c, vfs_getattr_nosec() in fs/stat.c, notify_change() in fs/attr.c. simple_setattr() is enough only for memory filesystems: a disk filesystem must allocate or free blocks for a size change and mark the inode dirty in its journal. Its usual skeleton is setattr_prepare(), then truncate_setsize() for ATTR_SIZE, then setattr_copy() and mark_inode_dirty(). getattr is needed when the inode does not hold the truth: network filesystems, or delayed allocation in ext4, which adds the reserved blocks to the count. When permission is NULL, the VFS sets IOP_FASTPERM in i_opflags and skips the test at the next lookup.
:::

## create() shows who does what

![D05-2. File creation: the VFS locks, the filesystem records, the dentry cache publishes](../diagrams/mermaid/D05-2-create.mmd)

::: notes
Everything between inode_lock() and inode_unlock() is in lookup_open() in fs/namei.c. The filesystem has four duties: allocate an inode and set its three tables, write the directory entry, do both in one transaction, and connect the dentry with d_instantiate_new(). That last call also clears I_NEW, so another task that found the inode by number can now use it. If the entry cannot be added, ext4_add_nondir() drops the link count and puts the inode on the orphan list. ext2_create() in fs/ext2/namei.c has the same shape without a journal: compare the two. No data block is allocated here, and nothing is durable: jbd2 commits the transaction later, or fsync() forces it.
:::

## file_operations: the generic functions do most of the work

| Method | When NULL | Locks held | Usual provider |
|---|---|---|---|
| `llseek` | Not seekable | None | `generic_file_llseek()` |
| `read_iter` | `-EINVAL` | None | `generic_file_read_iter()` |
| `write_iter` | `-EINVAL` | None: **you take** `i_rwsem` | `generic_file_write_iter()` |
| `mmap_prepare` | `-ENODEV` | `mmap_lock` | `generic_file_mmap_prepare()` |
| `fsync` | `-EINVAL` | None | `simple_fsync()`, or your own |
| `iterate_shared` | `-ENOTDIR` | `i_rwsem` shared | `dcache_readdir()` |
| `splice_read` | `-EINVAL` | None | `filemap_splice_read()` |
| `open`, `release` | Nothing to do | None | – |

::: notes
do_dentry_open() in fs/open.c translates missing pointers into file mode bits: FMODE_CAN_READ, FMODE_CAN_WRITE, FMODE_LSEEK. The write path is the one where the filesystem owns the locking. generic_file_write_iter() takes i_rwsem exclusive around __generic_file_write_iter(), then calls generic_write_sync() after the unlock, for O_SYNC and O_DSYNC. flush runs at each close() and its error is returned to the caller; release runs once, at the last reference, and its return value is ignored. Direct I/O needs FMODE_CAN_ODIRECT: iomap filesystems set it in their own open method. mmap still exists beside mmap_prepare, and a file may have only one of the two.
:::

## address_space_operations connect the page cache to the disk

| Method | Status | Folio on entry | Folio on return |
|---|---|---|---|
| `read_folio` | Required for buffered reads | Locked | Unlocked at completion |
| `readahead` | Default: `read_folio` | Locked | Same |
| `writepages` | Needed to write | – | Under writeback |
| `dirty_folio` | **Required** to write | Maybe locked | Dirty; no sleep |
| `write_begin` | Needed without iomap | – | Locked |
| `write_end` | Needed without iomap | Locked | Unlocked |
| `invalidate_folio` | With private data | Locked | Data dropped |
| `release_folio` | With private data | Locked | Data freed, or false |

::: notes
read_folio and readahead run with invalidate_lock shared, so a truncate cannot remove the blocks under them; write_begin and write_end run with i_rwsem exclusive. folio_mark_dirty() in mm/page-writeback.c calls dirty_folio without a test: a NULL pointer is an oops. The choice follows from folio->private: block_dirty_folio() for buffer heads, iomap_dirty_folio() for iomap, filemap_dirty_folio() for nothing. An iomap filesystem has no write_begin or write_end at all: iomap_file_buffered_write() calls the page cache itself; see xfs_address_space_operations in fs/xfs/xfs_aops.c. release_folio defaults to try_to_free_buffers(); without migrate_folio, memory compaction cannot move dirty folios. The writepage method is gone. This table is where the filesystem meets the block layer: read_folio, readahead and writepages build the bios of Module 07.
:::

## dentry_operations and export_operations serve special cases

| Method | Who needs it | Rule |
|---|---|---|
| `d_revalidate` | NFS, SMB, FUSE: names change elsewhere | RCU walk: `-ECHILD`, no sleep |
| `d_hash`, `d_compare` | Case-insensitive names | Never sleep |
| `d_delete` | Pseudo filesystems: drop unused dentries | `d_lock` held |
| `d_automount` | autofs, NFS submounts | May sleep |
| `fh_to_dentry` | Required for NFS export | May sleep |
| `fh_to_parent`, `get_parent` | Directories after a server reboot | May sleep |
| `commit_metadata` | Durable metadata for the NFS server | May sleep |

A plain disk filesystem has no `dentry_operations` at all.

::: notes
A file handle is an opaque key, usually inode number and generation, that must work after the inode left memory and after a reboot. generic_fh_to_dentry() in fs/libfs.c needs one function from you: an inode lookup that checks the generation, so an old handle does not open a new file that reuses the number. The number-only default encoder is generic_encode_ino32_fh(). name_to_handle_at() and open_by_handle_at() use the same methods from user space. exportfs_can_decode_fh() in include/linux/exportfs.h defines "exportable": fh_to_dentry exists. d_revalidate now receives the parent inode and the name, because the dentry's own fields may change during RCU walk.
:::

## Libraries provide most methods of a simple filesystem

| Library | Provides | Typical users |
|---|---|---|
| libfs (`fs/libfs.c`) | `simple_lookup()`, `ram_aops` | ramfs, debugfs |
| Page cache (`mm/filemap.c`) | `generic_file_read_iter()` | Almost all |
| Buffer cache (`fs/buffer.c`) | `sb_bread()`, `block_write_begin()` | ext4, FAT |
| mpage (`fs/mpage.c`) | `mpage_readahead()`, `mpage_writepages()` | ext2, FAT, HFS+ |
| iomap (`fs/iomap/`) | Buffered, direct, DAX, seek, fiemap | XFS, GFS2, EROFS |
| netfs (`fs/netfs/`) | Network I/O and caching | AFS, 9p, SMB |

::: embedded
A read-only filesystem for one product needs few methods of its own. Compare with EROFS or SquashFS before you write one.
:::

::: notes
simple_fill_super() builds a whole tree of fixed files from an array: enough for a control interface. In kernels of this generation, libfs dentries that live only in memory are created with d_make_persistent(), which replaced the old pattern of an extra dget(); see ramfs_mknod() in fs/ramfs/inode.c. seq_file, used by procfs, generates text files on demand. The buffer cache has two uses that must not be confused. For metadata, sb_bread() reads a block through the page cache of the block device. For file data, buffer heads are attached to the folios of the file. ext2 mixes libraries: mpage for buffered I/O and iomap for direct I/O.
:::

## get_block answers for one block, iomap for a whole extent

![D05-3. The same 32 KiB folio read with buffer_head and with iomap](../diagrams/svg/D05-3-buffer-head-iomap.svg)

::: notes
The figure assumes one contiguous extent and 4 KiB blocks. get_block_t is declared in include/linux/fs.h; a filesystem may return more than one block through bh->b_size, which mpage uses. In iomap, struct iomap_folio_state in fs/iomap/buffered-io.c holds the bitmap and two byte counters, for reads and writes in flight. Large folios are the main practical reason to convert. The porting document says that only iomap supports them; ext4 shows that this is no longer strictly true, since ext4_set_inode_mapping_order() also enables them on its buffer_head path. In 7.4, ext4 has a second, optional buffered path on iomap, behind the mount option buffered_iomap; ext4_iomap_aops is its table.
:::

## In 7.4, iomap asks the filesystem through one callback

```c
/* fs/ext2/inode.c */
static int ext2_iomap_begin(struct inode *inode, loff_t offset, loff_t length,
		unsigned flags, struct iomap *iomap, struct iomap *srcmap)
{
	/* ... ext2_get_blocks(), then: */
	iomap->offset = (u64)first_block << blkbits;
	iomap->bdev = inode->i_sb->s_bdev;
	/* ... */
	iomap->type = IOMAP_MAPPED;
	iomap->addr = (u64)bno << blkbits;
	iomap->length = (u64)ret << blkbits;
	/* ... flags, hole case */
}
DEFINE_IOMAP_ITER_NEXT_END(ext2_iomap_next, ext2_iomap_begin, ext2_iomap_end);
```

The macro builds `ext2_iomap_next()`: end one mapping, begin the next.

::: older
Up to 7.3, callers could pass a `struct iomap_ops` with `iomap_begin` and `iomap_end`. Linux 7.4 removed it.
:::

::: notes
The type is iomap_iter_next_fn in include/linux/iomap.h. It returns 1 to continue, 0 when the range is done, or a negative error. iomap_iter() in fs/iomap/iter.c is the loop. A caller passes the function: ext2_dio_read_iter() gives ext2_iomap_next to iomap_dio_rw(). The begin and end functions keep their old signatures, so a port is mechanical: DEFINE_IOMAP_ITER_NEXT() without an end function, DEFINE_IOMAP_ITER_NEXT_END() with one. The helper is always inlined, so begin and end become direct calls, without the cost of a retpoline. begin runs without folio locks: buffered writes lock the folio after it, so a mapping can become stale. A filesystem that changes extents under writeback implements iomap_valid() and a sequence number in validity_cookie, as XFS does.
:::

## Lock order and reclaim rules prevent most deadlocks

Take locks from the outside to the inside:

```text
s_umount
  sb_start_write()                 freeze protection
    i_rwsem (parent, then child)
      invalidate_lock
        folio lock
          transaction, then your own allocator locks
```

- An allocation with `GFP_KERNEL` can enter reclaim, which can call **your** `evict_inode`
- Inside a transaction or under an allocator lock, use a scope: `memalloc_nofs_save()` … `memalloc_nofs_restore()`
- The scope covers functions that you call and that know nothing about it

::: warning
ext4 starts its transaction **before** it locks a folio in `ext4_write_begin()`. Choose one order, write it down, and let lockdep check it.
:::

::: notes
The order above is a simplification: mmap_lock sits between i_rwsem and invalidate_lock on the fault path, and s_umount is not held during normal writes. The comment at the top of mm/filemap.c has the full list. ext4 documents its own order at the top of fs/ext4/super.c. The scope sets PF_MEMALLOC_NOFS in the task, and the page allocator then clears __GFP_FS; see include/linux/sched/mm.h. ext4 opens one with each journal handle (fs/ext4/ext4_jbd2.c), and readahead does it for you in mm/readahead.c. Below the filesystem, a block driver needs the stronger memalloc_noio_save(). Lockdep has a map for this, so a missing scope is reported even when memory is plentiful.
:::

## Freeze, shutdown, and unmount end activity in different ways

| Event | Trigger | What the filesystem must do |
|---|---|---|
| Freeze | `FIFREEZE`, `dmsetup suspend`, LVM snapshot | Reach a consistent image: empty the journal in `freeze_fs` |
| Thaw | `FITHAW`, `dmsetup resume` | Undo it in `unfreeze_fs` |
| Shutdown | Device removed, fatal error, test ioctl | Fail all new operations, start no I/O |
| Unmount | `umount()`, last reference | `kill_sb`: write everything, release everything |

`freeze_super()` blocks writers in three levels: `SB_FREEZE_WRITE`, `SB_FREEZE_PAGEFAULT`, `SB_FREEZE_FS`.

::: embedded
A frozen filesystem on a dm device gives a consistent snapshot for an update or a backup, without an unmount.
:::

::: notes
freeze_super() in fs/super.c waits for level 1, then level 2, then calls sync_filesystem(), waits for level 3, and calls freeze_fs. A filesystem that starts transactions from its own threads must take the third level with sb_start_intwrite(). FIFREEZE on a filesystem with neither freeze_fs nor freeze_super returns EOPNOTSUPP (fs/ioctl.c). For removal, the block layer calls the mark_dead operation of the device's holder: fs_bdev_mark_dead() evicts what it can and calls the shutdown method. In between, remove_bdev lets a multi-device filesystem continue without the lost disk. dmsetup suspend reaches the filesystem through bdev_freeze(), unless --nolockfs is given.
:::

## Lab 05: register an empty filesystem type

1. Build and load the module in `start/`; look for `emptyfs` in `/proc/filesystems`
2. Register the type; the entry appears, and a mount still fails
3. Write `init_fs_context`, `get_tree`, and `fill_super`; mount it
4. Add the option `mode=`, then show it in `/proc/mounts`

```sh
grep emptyfs /proc/filesystems
mount -t emptyfs -o mode=700 none /mnt/empty
stat -f -c 'type 0x%t' /mnt/empty
touch /mnt/empty/file        # why EACCES?
mkdir /mnt/empty/dir         # why EPERM?
```

::: notes
Allow 25 minutes. Everything is in labs/lab05, and check.sh verifies the solution. The two error messages at the end are the point of the lab: nothing in the module returns them. They come from lookup_open() and vfs_mkdir(), which find NULL pointers in simple_dir_inode_operations. Ask the group to predict them first. A good extension is a second mount: compare st_dev of the two directories, then replace get_tree_nodev() with get_tree_single() and compare again. Load modules only in the lab VM.
:::

## Key takeaways

- Registration adds a name; the work starts in `init_fs_context`
- The get_tree helper decides which mounts share a superblock
- The VFS locks directories for you; in `write_iter`, you take `i_rwsem`
- A NULL method means a default, an error, or an oops: check the caller
- `read_folio` and `readahead` get locked folios, and I/O completion unlocks them
- iomap in 7.4 uses one `iomap_next` callback, built from begin and end functions
- Under your own locks, allocate inside a `memalloc_nofs_save()` scope

::: notes
A useful habit when you read an unknown filesystem: find its tables with grep for "_operations = {" and "_ops = {", and split the entries into three groups: library functions, thin wrappers, and own code. The third group is the filesystem. For ext2 it is mainly inode allocation, block mapping, and directory entries. Module 06 applies this view to the families of filesystems, Module 07 follows the bios that these methods create, and Module 18 fills the tables for tinyfs, one step at a time.
:::

## Quiz

1. A filesystem has no `create` method. What does `open(O_CREAT)` return, and where does the value come from?
2. Who unlocks a folio after `read_folio`?
3. A second mount of `/dev/sda1` uses other options. Why are they ignored?
4. Why must a transaction not allocate memory with a plain `GFP_KERNEL`?
5. What does `iomap_next` do at its second call for one operation?

::: notes
1. EACCES, from lookup_open() in fs/namei.c, which tests the pointer. 2. The filesystem, or its I/O completion handler: folio_end_read() sets uptodate and unlocks in one step. If the page is served from memory, the filesystem unlocks before it returns. 3. get_tree_bdev() finds the existing superblock by device number, so fill_super() does not run; use a remount to change options. 4. Reclaim may evict an inode of the same filesystem, whose eviction needs a transaction, while the current one waits for memory: a deadlock. Use memalloc_nofs_save(). 5. It ends the previous mapping, with the number of bytes really processed, then maps the next range, or returns 0 when the range is complete.
:::
