# C. VFS method reference

Every method of the seven operation tables of a filesystem, in Linux 7.4. The signatures come from `include/linux/fs.h`, `fs/super_types.h`, `dcache.h`, `exportfs.h`, and `fs_context.h`. Locks come from `Documentation/filesystems/locking.rst`, compared with the callers. The default comes from the code of the caller, named in the table.

How to read the tables:

- Signatures are short: `sb`, `inode`, `dir` (inode of a directory), `dentry`, `file`, `folio`, and `idmap` (`const struct mnt_idmap *`) stand for a pointer to the structure of that name. A return type is given when it is not `int`.
- **Locks held**: what the VFS holds at the call. "None" does not mean alone: other tasks can be in the same method.
- **If NULL**: what happens without the method. **Required** means that the kernel calls the pointer without a test, or that the object is useless without it.
- All methods run in process context and may sleep, unless the table says otherwise.

::: warning
`locking.rst` and `vfs.rst` are not always up to date. Section C.8 lists the differences found in 7.4. When the text and the code disagree, the code is right.
:::

## C.1 super_operations

Set in `sb->s_op` by `fill_super()`.

| Method | Called for | Locks held | If NULL |
|---|---|---|---|
| `inode *alloc_inode(sb)` | A new inode, `alloc_inode()` | None | A plain `struct inode` from the VFS cache |
| `void destroy_inode(inode)` | End of an inode, before the RCU grace period | None | Nothing |
| `void free_inode(inode)` | Free the memory, **RCU callback: must not sleep** | None | VFS cache; with `destroy_inode` and no `free_inode`, the VFS frees nothing |
| `void dirty_inode(inode, flags)` | Inode marked dirty, `__mark_inode_dirty()` | None; the caller may hold its own | Only the VFS dirty state changes |
| `write_inode(inode, wbc)` | Write the inode, `__writeback_single_inode()` | None; `I_SYNC` is set on the inode | Returns 0. Journaling filesystems write inodes through the journal |
| `sync_inode_metadata(inode, wbc)` | Wait for metadata sent by an earlier asynchronous `write_inode` | None; `I_SYNC` is set | **Required** if the filesystem calls `set_inode_metadata_writeback()`, else unused |
| `drop_inode(inode)` | Last reference dropped, `iput_final()` | **`inode->i_lock`: must not sleep** | `inode_generic_drop()`: keep in the cache while a link exists. `inode_just_drop`: never keep |
| `void evict_inode(inode)` | Inode leaves memory, `evict()` | None; `I_FREEING` is set | `truncate_inode_pages_final()` and `clear_inode()`. Your method must call both |
| `void put_super(sb)` | Unmount, after all inodes are evicted | `s_umount` write | Nothing. Not called if `s_root` was never set |
| `sync_fs(sb, wait)` | `sync()`, `syncfs()`, unmount, freeze; twice, `wait` = 0 then 1 | `s_umount` read; write at unmount and freeze | Only inodes and the block device are written |
| `freeze_super(sb, who, owner)` | Replaces the whole freeze sequence | None | `freeze_super()` |
| `freeze_fs(sb)` | Last step of the freeze: clean journal | `s_umount` write, all writers stopped | `FIFREEZE` fails with `EOPNOTSUPP` if `freeze_super` is NULL too |
| `thaw_super(sb, who, owner)` | Replaces the whole thaw sequence | None | `thaw_super()` |
| `unfreeze_fs(sb)` | First step of the thaw | `s_umount` write | Nothing |
| `statfs(dentry, kstatfs)` | `statfs()`, `df` | None; `s_umount` read from `ustat()` | `ENOSYS`. `simple_statfs()` for a virtual filesystem |
| `void umount_begin(sb)` | `umount -f`: abort waiting requests | None | Nothing. Useful for network filesystems and FUSE |
| `show_options(seq, dentry)` | Options in `/proc/<pid>/mounts`, `mountinfo`, `statmount()` | `namespace_sem` read | No option is shown |
| `show_devname(seq, dentry)` | Device field of the same files | `namespace_sem` read | The name given at mount time |
| `show_path(seq, dentry)` | Root field of `mountinfo` | `namespace_sem` read | Path of the dentry in the filesystem |
| `show_stats(seq, dentry)` | `/proc/<pid>/mountstats` | `namespace_sem` read | Nothing more is shown |
| `ssize_t quota_read(sb, type, data, len, off)` | Read a quota file (`CONFIG_QUOTA`) | Quota locks (`dqio_sem`) | **Required** for quota files that belong to the filesystem |
| `ssize_t quota_write(sb, type, data, len, off)` | Write a quota file | Quota locks | As above |
| `dquot __rcu **get_dquots(inode)` | Quota pointers of an inode | None | **Required** with quotas |
| `long nr_cached_objects(sb, sc)` | Shrinker: count private objects, `super_cache_count()` | None when counting; `s_umount` read when scanning | 0 |
| `long free_cached_objects(sb, sc)` | Shrinker: free them, `super_cache_scan()` | `s_umount` read | **Required** with `nr_cached_objects`. Call `cond_resched()` in loops |
| `remove_bdev(sb, bdev)` | One device of the filesystem is gone; 0 means "continue" | `s_umount` read | The filesystem is shut down. btrfs uses it |
| `void shutdown(sb)` | The device is gone, `fs_bdev_mark_dead()` | `s_umount` read | Only the caches are emptied |
| `void report_error(event)` | An error reported by `fserror`, from a workqueue | None | Only fanotify listeners are told |

## C.2 inode_operations

Set in `inode->i_op`. In the "Locks" column, `i_rwsem` is the lock of the inode of the first argument, unless the table names another one.

| Method | Called for | Locks held | If NULL |
|---|---|---|---|
| `dentry *lookup(dir, dentry, flags)` | A name that is not in the dentry cache | `i_rwsem` of dir, shared (exclusive in `open(O_CREAT)`) | The inode is not a directory for a path walk: `ENOTDIR` |
| `char *get_link(dentry, inode, done)` | Follow a symbolic link | None. **`dentry` NULL: RCU-walk, do not sleep**, return `-ECHILD` to be called again | **Required** for a symlink, even with `i_link` |
| `permission(idmap, inode, mask)` | Each directory of a path, each open | None. **`MAY_NOT_BLOCK`: RCU-walk** | `generic_permission()`: mode bits and ACL |
| `posix_acl *get_inode_acl(inode, type, rcu)` | Read an ACL for a permission check | None. `rcu` true: do not sleep | No ACL |
| `readlink(dentry, buf, len)` | `readlink()` on an object with a special link | None | The text from `get_link` |
| `create(idmap, dir, dentry, mode)` | New regular file | `i_rwsem` of dir, exclusive | `EACCES` |
| `link(old, dir, new)` | Hard link | Exclusive: dir, and the target inode | `EPERM` |
| `unlink(dir, dentry)` | Remove a name | Exclusive: dir, and the victim | `EPERM` |
| `symlink(idmap, dir, dentry, text)` | New symbolic link | Exclusive: dir | `EPERM` |
| `dentry *mkdir(idmap, dir, dentry, mode)` | New directory. Returns NULL, another dentry, or an error | Exclusive: dir | `EPERM` |
| `rmdir(dir, dentry)` | Remove a directory; the method checks that it is empty | Exclusive: dir, and the victim | `EPERM` |
| `mknod(idmap, dir, dentry, mode, dev)` | Device node, FIFO, socket | Exclusive: dir | `EPERM` |
| `rename(idmap, dir1, old, dir2, new, flags)` | Rename, exchange, whiteout | Exclusive: both parents, the non-directories, and a directory that changes parent; `s_vfs_rename_mutex` between two directories | `EPERM`. Return `EINVAL` for a flag that you do not support |
| `setattr(idmap, dentry, iattr)` | `chmod`, `chown`, `truncate`, `utimensat` | Exclusive | `simple_setattr()` |
| `getattr(idmap, path, kstat, mask, flags)` | `stat()`, `statx()` | None | `generic_fillattr()`: fields of the inode |
| `ssize_t listxattr(dentry, list, size)` | `listxattr()` | None | Only the names from the security module |
| `fiemap(inode, info, start, len)` | `FS_IOC_FIEMAP` | None | `EOPNOTSUPP` |
| `update_time(inode, type, flags)` | atime, mtime, ctime. Flag `IOCB_NOWAIT`: return `-EAGAIN` and do not sleep | None for atime; usually exclusive in a write | `generic_update_time()`: change the inode and mark it dirty |
| `void sync_lazytime(inode)` | Delayed timestamps (`lazytime`) become real | None | `mark_inode_dirty_sync()` |
| `atomic_open(dir, dentry, file, flags, mode)` | Lookup, create, and open in one request; cached positive dentries do not use it | dir: shared; exclusive with `O_CREAT` | `lookup()`, then `create()`, then `open()` |
| `tmpfile(idmap, dir, file, mode)` | `O_TMPFILE`; ends with `finish_open_simple()` | None | `EOPNOTSUPP` |
| `posix_acl *get_acl(idmap, dentry, type)` | Read an ACL when a dentry is needed (FUSE, 9p, overlayfs) | None | `get_inode_acl()` |
| `set_acl(idmap, dentry, acl, type)` | Change an ACL; `chmod` with ACLs | Exclusive | `EOPNOTSUPP` |
| `fileattr_get(dentry, fa)` | `chattr` flags, project ID, `FS_IOC_FSGETXATTR` | None, or exclusive before a set | `ENOIOCTLCMD`, and the ioctl goes to `unlocked_ioctl` |
| `fileattr_set(idmap, dentry, fa)` | Change them | Exclusive | As above |
| `offset_ctx *get_offset_ctx(inode)` | Directory cursors of libfs, `simple_offset_*()` | None | **Required** with `simple_offset_dir_operations`. tmpfs uses it |

## C.3 file_operations

Set in `inode->i_fop`, and copied to `file->f_op` at open. The table is shared with character devices; some methods make no sense for a filesystem. The VFS holds no lock unless the table says so. `f_pos_lock` serializes calls that use the file position of a shared descriptor.

| Method | Called for | Locks held | If NULL |
|---|---|---|---|
| `owner`, `fop_flags` | Not methods: the module to pin, and `FOP_*` capability flags | | |
| `loff_t llseek(file, off, whence)` | `lseek()` | `f_pos_lock` when needed | `ESPIPE`: `FMODE_LSEEK` is cleared at open |
| `ssize_t read(file, buf, len, pos)` | `read()`, for simple files | None | `read_iter`. Do not set both |
| `ssize_t write(file, buf, len, pos)` | `write()` | None | `write_iter` |
| `ssize_t read_iter(kiocb, iter)` | `read`, `readv`, AIO, io_uring, kernel readers | None. `IOCB_NOWAIT`: return `-EAGAIN` rather than wait | `EINVAL` without `read` |
| `ssize_t write_iter(kiocb, iter)` | The same for writes. Takes `i_rwsem` itself | None | `EINVAL` without `write` |
| `iopoll(kiocb, batch, flags)` | Completion polling of direct I/O | None | An `IORING_SETUP_IOPOLL` ring refuses the file |
| `iterate_shared(file, ctx)` | `getdents64()` | `i_rwsem` shared, `f_pos_lock` | `ENOTDIR` |
| `__poll_t poll(file, table)` | `poll`, `select`, `epoll` | None | Always readable and writable (`DEFAULT_POLLMASK`); `epoll` refuses the file |
| `long unlocked_ioctl(file, cmd, arg)` | `ioctl()` not handled by the VFS | None | `ENOTTY` |
| `long compat_ioctl(file, cmd, arg)` | 32-bit program on a 64-bit kernel | None | `ENOTTY`. `compat_ptr_ioctl` is enough for most |
| `mmap(file, vma)` | `mmap()`, older form | `mmap_lock` write | `ENODEV` without `mmap_prepare` |
| `mmap_prepare(desc)` | `mmap()`, current form: fills a descriptor before the area exists. Do not set both | `mmap_lock` write | As above |
| `open(inode, file)` | Last step of `open()` | None; dir may be locked with `O_CREAT` and `atomic_open` | Success |
| `flush(file, owner)` | **Each** `close()` of a descriptor; its error goes to the caller | None | Nothing |
| `release(inode, file)` | The **last** reference to the file is gone; the return value is ignored | None | Nothing |
| `fsync(file, start, end, datasync)` | `fsync`, `fdatasync`, `O_DSYNC`, `msync` | None | `EINVAL` |
| `fasync(fd, file, on)` | `FASYNC` changes, and close | None | The flag is kept, without signals |
| `lock(file, cmd, file_lock)` | POSIX record locks | None | Locks of this machine only |
| `flock(file, cmd, file_lock)` | `flock()` | None | As above |
| `setlease(file, arg, lease, priv)` | Leases and delegations | None | `EINVAL`. Local filesystems use `generic_setlease` |
| `unsigned long get_unmapped_area(...)` | Choice of the address of a mapping | `mmap_lock` write | The generic choice |
| `check_flags(flags)` | `F_SETFL` | None | All flags are accepted |
| `ssize_t splice_write(pipe, file, pos, len, flags)` | `splice()`, `sendfile()` into the file | None | `EINVAL` |
| `ssize_t splice_read(file, pos, pipe, len, flags)` | `splice()`, `sendfile()` from the file | None | `EINVAL`. With `O_DIRECT` or DAX, the VFS calls `copy_splice_read()` instead |
| `void splice_eof(file)` | End of input during `sendfile()` (sockets) | None | Nothing |
| `long fallocate(file, mode, off, len)` | Preallocation, holes, zeroing | None; freeze protection | `EOPNOTSUPP` |
| `void show_fdinfo(seq, file)` | `/proc/<pid>/fdinfo/<fd>` | None | Only the generic lines |
| `unsigned mmap_capabilities(file)` | Kernels without MMU | None | Derived from the other methods |
| `ssize_t copy_file_range(in, pos, out, pos, len, flags)` | `copy_file_range()`: copy in the server or device | None; freeze protection | `remap_file_range()`, then `splice`, on one filesystem; `EXDEV` between two |
| `loff_t remap_file_range(in, pos, out, pos, len, flags)` | `FICLONE`, `FIDEDUPERANGE` | None; freeze protection | `EOPNOTSUPP` |
| `fadvise(file, off, len, advice)` | `posix_fadvise()` | None | `generic_fadvise()` |
| `uring_cmd(cmd, issue_flags)` | io_uring command (NVMe passthrough, FUSE, ublk) | None, or the lock of the ring | `EOPNOTSUPP` |
| `uring_cmd_iopoll(cmd, batch, flags)` | Completion polling of such a command | None | The command is not polled |
| `init_dma_buf_io_ctx(file, ctx)` | Direct I/O with a registered DMA buffer, `dma_buf_io_ctx_create()` | None | `EOPNOTSUPP` |

## C.4 address_space_operations

Set in `inode->i_data.a_ops`. "Folio" says whether the folio is locked at the call, and who unlocks it.

| Method | Called for | Folio and other locks | If NULL |
|---|---|---|---|
| `read_folio(file, folio)` | A folio that readahead did not bring, or a partial write | Locked, **the method unlocks it**, at the end of the I/O; `invalidate_lock` shared | **Required** for `mmap()` and buffered reads. `file` can be NULL |
| `void readahead(rac)` | Several folios, before they are needed | Locked, the method unlocks those that it submits; `invalidate_lock` shared | `read_folio()` for each folio |
| `writepages(mapping, wbc)` | Writeback, `fsync()`, `do_writepages()` | None | Returns 0: dirty data is never written |
| `bool dirty_folio(mapping, folio)` | A folio becomes dirty, `folio_mark_dirty()`. **Must not sleep** | Locked, or page table lock held | **Required** for writable mappings: called without a test |
| `write_begin(iocb, mapping, pos, len, foliop, fsdata)` | Before a buffered copy, `generic_perform_write()` | `i_rwsem` exclusive. Returns a **locked** folio | **Required** if you use `generic_perform_write()`; not used with iomap |
| `write_end(iocb, mapping, pos, len, copied, folio, fsdata)` | After the copy. Updates `i_size` | Locked, **the method unlocks it**; `i_rwsem` exclusive | As above |
| `sector_t bmap(mapping, block)` | `FIBMAP`, swap files, old boot loaders | None | `EINVAL` |
| `void invalidate_folio(folio, off, len)` | Truncate or hole: drop private data of the range | Locked; `invalidate_lock` exclusive | Nothing. **Required** with private data |
| `bool release_folio(folio, gfp)` | Drop private data before reclaim; false refuses | Locked, not under writeback | `try_to_free_buffers()`: assumes buffer heads |
| `void free_folio(folio)` | The folio left the page cache. **Must not sleep** | None that you can rely on | Nothing |
| `ssize_t direct_IO(kiocb, iter)` | `O_DIRECT` through `generic_file_read_iter()` | None for reads; `i_rwsem` for writes | `O_DIRECT` fails with `EINVAL` at open, unless `open()` sets `FMODE_CAN_ODIRECT` |
| `migrate_folio(mapping, dst, src, mode)` | Compaction, NUMA, CMA | Both locked. `MIGRATE_ASYNC`: must not block | Dirty folios cannot move, and the kernel warns once if `writepages` is set |
| `launder_folio(folio)` | Last chance to write a dirty folio before `invalidate_inode_pages2()` drops it | Locked | The invalidation fails with `EBUSY` if the folio is dirty |
| `bool is_partially_uptodate(folio, from, count)` | Read from a folio of which only some blocks are valid | Locked | The whole folio is read |
| `void is_dirty_writeback(folio, dirty, wb)` | Reclaim: the real state of a folio with private data. **Must not sleep** | None that you can rely on | The flags of the folio |
| `error_remove_folio(mapping, folio)` | Memory failure (ECC) on a cached page | Locked | Clean folios are dropped; dirty folios stay |
| `swap_activate(sis, file, span)` | `swapon` on a file | None on the folio | `generic_swapfile_activate()`, which uses `bmap()` |
| `void swap_deactivate(file)` | `swapoff` | None | Nothing |

## C.5 dentry_operations

Set for a whole filesystem with `set_default_d_op()`. Most local filesystems need none of them.

| Method | Called for | Locks held | If NULL |
|---|---|---|---|
| `d_revalidate(dir, name, dentry, flags)` | Is a cached name still valid? 1 yes, 0 no | None. **`LOOKUP_RCU`: do not sleep**, `-ECHILD` | Always valid |
| `d_weak_revalidate(dentry, flags)` | The walk ends on a dentry that was not looked up: `.`, `..`, a mount point, a magic link | None | Always valid |
| `d_hash(dentry, name)` | Hash of a name, for case-insensitive names | None. RCU: must not sleep | Hash of the bytes |
| `d_compare(dentry, len, str, name)` | Compare two names | None, or `d_lock`. RCU: must not sleep | Same length, same bytes |
| `d_delete(dentry)` | Last `dput()`: 1 means do not keep | `d_lock`: must not sleep | Keep |
| `d_init(dentry)` | New dentry, `__d_alloc()` | None | Nothing |
| `void d_release(dentry)` | Free the private data | None | Nothing |
| `void d_prune(dentry)` | The dentry is about to leave the hash table | `d_lock`: must not sleep | Nothing |
| `void d_iput(dentry, inode)` | The dentry loses its inode; the method must call `iput()` | None | `iput()` |
| `char *d_dname(dentry, buf, len)` | Name in `/proc/<pid>/fd` for objects without a path: pipes, sockets | None | The path from the tree |
| `vfsmount *d_automount(path)` | Mount something here when the walk crosses (NFS, AFS, `/proc`) | None | Called only for an inode with `S_AUTOMOUNT` |
| `d_manage(path, rcu)` | Hold or redirect a walk at this point (autofs) | None. `rcu` true: do not sleep | Called only if `DCACHE_MANAGE_TRANSIT` is set |
| `dentry *d_real(dentry, type)` | The dentry below a union (overlayfs) | None | The dentry itself |
| `bool d_unalias_trylock(dentry)` | Before an alias of a directory moves in the tree | `rename_lock`: must not sleep | The move is allowed |
| `void d_unalias_unlock(dentry)` | After the move | `rename_lock` | Nothing |

## C.6 export_operations

Set in `sb->s_export_op`. They turn an inode into a file handle and back, for nfsd and for `open_by_handle_at()`. Without the table, the filesystem cannot be exported.

| Method | Called for | Locks held | If NULL |
|---|---|---|---|
| `encode_fh(inode, fh, max_len, parent)` | Write a handle: usually inode number and generation | None | No handle: `EOPNOTSUPP`. `generic_encode_ino32_fh` exists |
| `dentry *fh_to_dentry(sb, fid, len, type)` | Find the object of a handle | None | **Required**: without it, `ESTALE`, and no export |
| `dentry *fh_to_parent(sb, fid, len, type)` | Find its parent, for subtree checks | None | `ESTALE` if the check needs it |
| `get_name(parent, name, child)` | Name of a child in a directory | None | The kernel reads the directory and compares inode numbers |
| `dentry *get_parent(child)` | Parent of a directory, to reconnect it to the tree | See C.8 | `EACCES` |
| `commit_metadata(inode)` | nfsd: make a change durable before the answer | None | `sync_inode_metadata()` |
| `permission(ctx, oflags)` | `open_by_handle_at()` with own rules (pidfs, nsfs) | None | The generic check |
| `file *open(path, oflags)` | The same, own open | None | `file_open_root()` |
| `flags`, `block_ops` | Not methods: `EXPORT_OP_*` for nfsd, and pNFS block layouts | | |

A filesystem with `open` or `permission` cannot be exported by nfsd (`exportfs_may_export()`).

## C.7 fs_context_operations

Set in `fc->ops` by `init_fs_context()`. `fsconfig()` holds the mutex of the context during these calls.

| Method | Called for | Locks held | If NULL |
|---|---|---|---|
| `void free(fc)` | The context is destroyed, or cleaned after a mount | None | Nothing |
| `dup(fc, src)` | Copy a context, `vfs_dup_fs_context()` (submounts) | None | `EOPNOTSUPP` |
| `parse_param(fc, param)` | One option; return `-ENOPARAM` for an unknown one | None | Only `source` and the generic flags are accepted |
| `parse_monolithic(fc, data)` | The option string of `mount(2)` | None | `generic_parse_monolithic()`: split at commas, call `parse_param` |
| `get_tree(fc)` | Find or create the superblock, and set `fc->root` | None at the call; on return, `s_umount` is held for writing | **Required** |
| `reconfigure(fc)` | Remount, `reconfigure_super()` | `s_umount` write | Only the generic flags, such as `ro`, change |

## C.8 Where the documentation and the code differ

Found in 7.4 while this table was written. Each line can be checked with one `grep`.

| Text | Code |
|---|---|
| `locking.rst` and `vfs.rst`: `update_time` returns `void`, with `int flags` | Returns `int`, with `unsigned int flags` (`fs.h`) |
| `locking.rst`: cross-directory rename takes `s_vfs_rename_sem` | The lock is a mutex, `s_vfs_rename_mutex` (`lock_rename()`) |
| `locking.rst`: `void truncate(inode)` is an inode operation | It does not exist any more; `setattr` does the work |
| `locking.rst`: `permission` has four arguments | Three (`fs.h`) |
| `locking.rst`: `iopoll(kiocb, bool spin)`, `flush(file)` | `iopoll(kiocb, batch, flags)`, `flush(file, owner)` |
| `vfs.rst`: without `writepages`, `mpage_writepages()` is used | Nothing is written (`do_writepages()`) |
| `vfs.rst`: `freeze_super(sb, who)` | A third argument, the owner |
| `vfs.rst`: `write_begin` returns a `struct page **` | `struct folio **` |
| Both: no text about `sync_inode_metadata`, `remove_bdev`, `shutdown`, `report_error`, `init_dma_buf_io_ctx` | See C.1 and C.3 |
| `exportfs.h`: `get_parent` is called with the `i_rwsem` of the child | `reconnect_one()` takes no lock before the call |
