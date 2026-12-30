---
module: 02
title: VFS objects and their lifetimes
part: I
minutes: 90
slides: 20
labs: lab02
kernel: 7.4
---

## Goal: know each object, who holds it, and when it dies

After this module you can:

- draw the VFS objects and the pointers between them
- tell what two descriptors share after `dup()`, `fork()`, or a second `open()`
- explain why a deleted file still uses space
- say which reference count or lock protects each object
- explain what the kernel frees under memory pressure, and what it cannot free

**Most kernel filesystem bugs are lifetime bugs: an object used too late, or kept too long.**

::: notes
The module has two halves. The first half describes the objects one by one: type, superblock, inode, dentry, file, mapping, mount, and the per-process tables. The second half is about time: how objects are created, shared, cached and freed. Insist on the difference between "in use" and "cached". A cached object has a reference count of zero but is still in memory and can come back without any I/O. Most confusion about dentries and inodes comes from this state.
:::

## The object model on one page

![D02-1. VFS objects, the field that links them, and the cardinality of each link](../diagrams/svg/D02-1-object-model.svg)

::: notes
Follow a descriptor from left to right: number, struct file, path (a mount and a dentry), inode, mapping, folios. Two links explain many surprises. The link from file to mount means that an open file keeps the mount busy, so umount fails with EBUSY. The link from dentry to inode can be NULL, which is a negative dentry. The f_mapping pointer normally equals inode->i_mapping; for a block device node it points to the mapping of the internal bdev inode, so that all nodes of one device share one cache.
:::

## Each object gets its behavior from a table

![D02-2. Objects, their operation tables, and what ext4 provides](../diagrams/graphviz/D02-2-operation-tables.dot)

::: notes
The filesystem sets s_op and s_root when it fills the superblock, then i_op, i_fop and a_ops each time it creates an inode. The VFS copies i_fop to file->f_op at open; the open() method can replace it, which is how character devices switch from def_chr_fops to the driver's table. One filesystem uses several tables: ext4 picks its address space operations from the journaling mode and from delayed allocation. ext4 sets default dentry operations only when the filesystem has the case folding or encryption feature.
:::

## `file_system_type`: the driver's identity card

```c
/* fs/ext4/super.c */
static struct file_system_type ext4_fs_type = {
	.owner			= THIS_MODULE,
	.name			= "ext4",
	.init_fs_context	= ext4_init_fs_context,
	.parameters		= ext4_param_specs,
	.kill_sb		= ext4_kill_sb,
	.fs_flags		= FS_REQUIRES_DEV | FS_ALLOW_IDMAP | FS_MGTIME |
				  FS_LBS,
};
```

| Flag | Meaning |
|---|---|
| `FS_REQUIRES_DEV` | needs a block device; absent: `nodev` in `/proc/filesystems` |
| `FS_USERNS_MOUNT` | can be mounted by root of a user namespace |
| `FS_ALLOW_IDMAP` | supports idmapped mounts |
| `FS_LBS` | supports a block size larger than a page |

::: notes
register_filesystem() adds the structure to a global list. mount finds it by name, and if it is missing the kernel asks modprobe for the alias fs-NAME. init_fs_context() starts the configuration of a mount (module 5), and kill_sb() ends the life of a superblock: kill_block_super() for a device, kill_anon_super() when there is none. The old mount() callback is gone. FS_USERNS_MOUNT is a security decision: it exposes the parser of the filesystem to unprivileged users, and this is why on-disk filesystems do not set it. FS_MGTIME asks for fine-grained timestamps when somebody has read them.
:::

## `super_block`: one instance of a filesystem

| Field | Role |
|---|---|
| `s_op`, `s_root` | operations; dentry of the root directory |
| `s_bdev`, `s_bdi` | device; writeback state |
| `s_active` | active references: mounts and other users |
| `s_passive` | references that only keep the memory |
| `s_umount` | read/write semaphore: held for write to unmount or remount |
| `s_inodes`, `s_dentry_lru`, `s_inode_lru` | all inodes; unused dentries and inodes |
| `s_writers` | freeze state, for snapshots and suspend |

**One superblock, many mounts: a bind mount or a second mount of the same device reuses it.**

::: notes
There are two counts because there are two questions. s_active answers "is the filesystem in use?": when it reaches zero, deactivate_super() shuts the filesystem down. s_passive, named s_count in older kernels, answers "can the memory be freed?": code that walks the list of superblocks takes a passive reference, then tries s_umount, and checks whether the filesystem is still alive. s_writers is a set of per-CPU semaphores. Every modification passes sb_start_write() or mnt_want_write(), so freeze_super() can block new writers and wait for the current ones.
:::

## `inode`: the file itself, without its name

- Identity: `i_ino`, `i_sb`; type and rights: `i_mode`, `i_uid`, `i_gid`
- Size and links: `i_size`, `i_blocks`, `i_nlink`
- Behavior: `i_op` for names and attributes, `i_fop` copied to each open file
- Data: `i_mapping`, usually `&i_data`, the page cache of the file

| Lock | Protects |
|---|---|
| `i_rwsem` | content changes and size; for a directory, its entries |
| `i_lock` (spinlock) | `i_state`, counts, short updates |
| `i_mapping->invalidate_lock` | page cache fill against truncate and hole punch |

**Two counts, two meanings: `i_nlink` counts names on disk, `i_count` counts users in memory.**

::: notes
The name is not in the inode because a file can have several names, or none. i_ino is a 64-bit value on every architecture in 7.4. The state bits, such as I_NEW, I_DIRTY_PAGES and I_FREEING, are read and set through helpers like inode_state_read(), which check that i_lock is held. i_rwsem is held shared for lookups and exclusive for creation in a directory. Lock order, from the comment at the top of fs/inode.c: s_inode_list_lock, then i_lock, then the LRU lock; the writeback list lock comes before i_lock.
:::

## `dentry`: one name in one directory, only in memory

- `d_name`, `d_parent`: the name and where it is; the hash key is both
- `d_inode`: the file, or NULL for a **negative** dentry
- `d_lockref`: spinlock and reference count in one 64-bit word
- `d_seq`: sequence count; lets a reader detect a concurrent rename or unlink

| State | Meaning |
|---|---|
| Positive | the name exists |
| Negative | the name does not exist, and the kernel remembers it |
| In lookup | one task is asking the filesystem, others wait |
| Unhashed | no new lookup can find it, current holders still use it |

::: notes
A dentry has no on-disk form: directories on disk hold directory entries, which each filesystem encodes in its own way. The dentry is the cached answer to the question "what is NAME in directory PARENT?". Short names are stored inside the structure, and longer ones in a separate allocation freed after an RCU delay. A child holds a reference on its parent, so the path from any dentry to the root is always in memory. This makes d_path() and ".." possible without I/O. Hard links are several dentries on the i_dentry list of one inode; a directory has at most one.
:::

## Dentry states

![D02-5. States of a dentry](../diagrams/svg/D02-5-dentry-states.svg)

::: notes
d_delete() decides what unlink does. If the caller is the only user, the dentry becomes negative and stays in the hash: programs often recreate a file they have just deleted. If someone else holds it, for example an open file, it is only unhashed, and d_inode stays valid for the holder. The 7.4 sysctl fs.dentry-negative, 0 by default, can ask for the dentry to be unhashed in the first case too. dentry_free() waits for an RCU grace period, because a lockless walk may still be reading the name.
:::

## `file`: one open, with its own position

| Field | Role |
|---|---|
| `f_path` | the mount and the dentry used to open it |
| `f_op`, `private_data` | operations, driver or filesystem state |
| `f_pos`, `f_pos_lock` | current offset, and the mutex that makes `read()` atomic for it |
| `f_flags`, `f_mode` | `O_*` flags; what this open may do |
| `f_cred` | credentials at open time |
| `f_ra` | readahead state |
| `f_wb_err` | last writeback error this open has seen |
| `f_ref` | reference count |

**Permissions are checked at `open()`. After that the `struct file` is the permission.**

::: notes
That last point is why passing a descriptor over a Unix socket is a way to delegate access, and why chmod does not affect files that are already open. f_cred lets a filesystem check the opener rather than the caller, which matters when a privileged process writes to a descriptor that it received. f_pos_lock is taken only when the file is shared or when the filesystem asks for it. The slab cache of struct file is SLAB_TYPESAFE_BY_RCU: a lockless fget can see an object that was freed and reused, so it checks the pointer again after it gets the reference.
:::

## `address_space`: the page cache of one inode

- `i_pages`: an XArray, indexed by page offset, that holds **folios**
- Marks in the XArray: `PAGECACHE_TAG_DIRTY`, `_WRITEBACK`, `_TOWRITE`
- `a_ops`: how to read, dirty, and write folios of this file
- `i_mmap`: tree of the memory areas that map this file
- `wb_err`: last writeback error, reported by `fsync()` once per open file
- `invalidate_lock`: keeps truncate and page cache fills apart

```text
i_pages:  index 0        4        8                 24
          [ folio, 4 p ] [ 4 p  ] [ folio, 16 pages ] ...
```

**A lookup needs only RCU and a folio reference. A change needs the lock of the XArray.**

::: notes
The name is old and misleading: it is not the address space of a process. A large folio occupies several indexes with one entry, so a 64 KiB read can cost one lookup instead of sixteen. The marks are propagated up the tree, so "find the next dirty folio" skips clean subtrees. This is what makes writeback of a huge, mostly clean file cheap. Folio sizes depend on the filesystem: it must announce a range of orders for the mapping, and ext4 in 7.4 does. Large folios also need CONFIG_TRANSPARENT_HUGEPAGE, which the lab kernels do not have. The picture is an example, not a trace.
:::

## `mount`, `vfsmount`, `path`: where a filesystem is visible

```c
/* fs/mount.h, shortened */
struct mount {
	struct hlist_node mnt_hash;
	struct mount *mnt_parent;
	struct dentry *mnt_mountpoint;
	struct vfsmount mnt;
	/* ... */
};
```

- `struct vfsmount` is the public part: `mnt_root`, `mnt_sb`, `mnt_flags`, `mnt_idmap`
- `struct path` = `{ vfsmount, dentry }`: a dentry alone does not say where you are
- `noexec`, `nosuid`, and idmaps belong to the **mount**; `sync` and the journal belong to the **superblock**

::: notes
The same dentry can be visible at several places, through bind mounts or in several namespaces. So "the parent directory of /mnt/x" has an answer only if the mount is known: at the root of a mount, ".." must jump to the mount point in the parent mount. For this reason almost every internal function takes a struct path. A filesystem sees only dentries and inodes, never the mount, except for the idmap that is passed to inode operations. Module 5 covers propagation and namespaces.
:::

## Process side: descriptor table, root, and namespace

| Structure | Content | Shared by |
|---|---|---|
| `files_struct` | reference count, lock, pointer to the `fdtable` | threads (`CLONE_FILES`) |
| `fdtable` | array of `struct file *`, close-on-exec bits | replaced when it grows |
| `fs_struct` | root, working directory, umask | threads (`CLONE_FS`) |
| `nsproxy` | mount namespace, and the other namespaces | until `unshare()` |

- `fork()` **copies** the table and takes a reference on each `struct file`
- `fdget()` avoids the atomic operation when the table has only one user
- The table grows by RCU replacement: readers never lock

::: notes
A descriptor is an index, nothing more. The first 64 entries are embedded in files_struct. Lookup reads the fdtable under RCU, takes a reference with file_ref_get(), then checks that the slot still holds the same pointer. fdget() is the optimization for single-threaded processes: if nobody else can close the descriptor during the call, no reference is needed. This is also why a system call must not close a descriptor that it borrowed with fdget(). close_range() and O_CLOEXEC exist because fork copies everything.
:::

## What `dup()`, `fork()`, and a second `open()` share

![D02-3. Sharing between descriptors, open files, names, and the inode](../diagrams/graphviz/D02-3-descriptor-sharing.dot)

::: notes
The rule: only open() creates a struct file. dup() and fork() add references to an existing one, so the offset and the status flags are shared: a child that reads moves the position of its parent. That is what makes shell redirections of several commands to one file append correctly. A second open(), even of the same name, has its own offset. O_CLOEXEC is not in the struct file: it is a bit of the table, per descriptor. BSD locks and OFD locks belong to the struct file, but POSIX locks belong to the process, see module 4.
:::

## Life of an inode, and the calls that end it

![D02-4. Life cycle of an inode](../diagrams/svg/D02-4-inode-life.svg)

**`fput()` drops the dentry and the mount; the last `dput()` calls `iput()`.**

::: notes
iget_locked() returns a ready inode, or a new one with I_NEW set that the caller must fill, then unlock_new_inode(). iput_final() asks drop_inode(), or inode_generic_drop(): "drop" when no link is left. evict() removes the inode from its lists, waits for writeback, and calls evict_inode(), which truncates the data of an unlinked file. iput() can sleep: never call it under a spinlock. fput() is deferred, through task work or a workqueue, so that filesystem code never runs deep inside a caller that holds locks; close() runs it before it returns. ->flush() runs at each close(), ->release() once, at the last reference.
:::

## A deleted file lives until its last user leaves

```text
before                       free   1945 MiB
written                      free   1881 MiB   st_nlink 1, st_size 64 MiB
after unlink()               free   1881 MiB   st_nlink 0, st_size 64 MiB
after close() of one fd      free   1881 MiB   st_nlink 0, st_size 64 MiB
after the last close()       free   1945 MiB
```

- `unlink()` removes a name: `i_nlink` goes to 0, `i_count` does not
- `O_TMPFILE` starts in this state; `linkat()` can give it a name later
- `/proc/PID/fd/N` still opens it: a way to recover the data

::: embedded
A daemon that holds a deleted log file can fill a small partition. `du` does not see it; `df` does. Look for `(deleted)` in `/proc/*/fd`.
:::

::: notes
The output is from labs/lab02/solution/holder.c on ext4 in the lab VM: the program creates a 64 MiB file, unlinks it, duplicates the descriptor, then closes both. On a crash, a file in this state must not leak: ext4 puts the inode on an on-disk orphan list at unlink time and finishes the deletion at the next mount. vfs_tmpfile() marks the inode I_LINKABLE unless O_EXCL was given. The opposite case also exists: umount fails with EBUSY because the open file holds the mount, and umount -l only hides the tree until the last file is closed.
:::

## End of a superblock: `deactivate_super()`

The last active reference triggers `kill_sb()`. For a disk filesystem, `kill_block_super()` calls `generic_shutdown_super()`:

1. `shrink_dcache_for_umount()`: no dentry may remain in use
2. `sync_filesystem()`: write data and metadata, wait
3. clear `SB_ACTIVE`, then `evict_inodes()`: nothing goes back to the cache
4. `s_op->put_super()`: the filesystem closes its journal and frees its state
5. Check: an inode still on the list is a bug ("Busy inodes after unmount")

Then the block device is flushed and released.

**A reference leak in a filesystem module shows up here, long after the bug.**

::: notes
The order matters. Dentries go first because each one holds an inode. SB_ACTIVE is cleared so that iput_final() evicts inodes instead of caching them. If your module forgets an iput() on an error path, umount prints the busy inodes message and names the filesystem type; with CONFIG_DEBUG_VFS more checks are active. A missing dput() is reported in step 1, with the name of the dentry. Test every module with a mount and umount loop on the debug kernel; the labs of part III do exactly this.
:::

## Under memory pressure, shrinkers empty the caches

- `dput()` and `iput()` put unused objects on **LRU lists**, one set per superblock, per NUMA node, per memory cgroup
- Reclaim calls `super_cache_scan()`: dentries first, then inodes, then private objects of the filesystem
- An object used since the last pass gets a second chance
- `vm.vfs_cache_pressure` (100): higher frees these caches sooner; 0 never frees them

An inode is **not** on the LRU while it is dirty, or while it has cached folios that page reclaim can still take.

```text
/proc/sys/fs/dentry-state   total  unused          negative
after find /                 5210    4046   45  0       160  0
after drop_caches = 2        1146      25   45  0         5  0
```

::: notes
The second chance uses the flags DCACHE_REFERENCED and I_REFERENCED. The scan needs s_umount, taken with trylock, and refuses to run if the allocation cannot enter filesystem code (no __GFP_FS), otherwise reclaim could deadlock on filesystem locks. The denominator of the pressure ratio is now a sysctl too, vm.vfs_cache_pressure_denom. Dentries and inodes are reclaimable slab, so they appear in SReclaimable of /proc/meminfo. A value of 0 can lead to out-of-memory conditions, so do not use it to "keep the cache warm". The numbers are from the lab VM; the header line is added. Most dentries were unused, so one pass freed them.
:::

## Lab 02: life of a deleted, open file

**Objective:** show that the space of an unlinked file comes back only after the last `close()`.

1. Complete `labs/lab02/start/holder.c`: `unlink()`, `dup()`, `close()`
2. Predict the free space after each step, then run it on ext4
3. Run it with `pause`; copy the content from `/proc/PID/fd/N`
4. Try `umount`: what error do you get?
5. Trace the last `close()` with `lifetime.bt`

**Expected result:** free space changes at the last `close()`, not at `unlink()`, and the trace shows `evict` with `i_nlink 0`.

::: notes
Allow 30 minutes. Most students predict the first part correctly but expect the first close() to free the blocks: dup() added a reference on the struct file. In the trace, note the order: evict(), then ext4_evict_inode(), then ext4_truncate(). As an extension, replace open() and unlink() with O_TMPFILE, then use linkat() with AT_EMPTY_PATH or /proc/self/fd to publish the file. Another extension: map the file with mmap(), close every descriptor, and see that the mapping also holds the struct file.
:::

## Key takeaways

- Name (dentry), file (inode), and open (file) are three objects with three lifetimes
- Only `open()` creates a `struct file`; `dup()` and `fork()` share it
- Zero references means "cached", not "freed", except when the file has no name left
- Mount flags belong to the mount, filesystem state to the superblock

::: notes
Draw the object model again from memory, with the group, and add the reference counts: f_ref on the file, the lockref on the dentry, i_count on the inode, s_active on the superblock, and the per-CPU count of the mount. Then follow one close() of the last descriptor through all of them. Each arrow is a reference taken at open time and dropped at close time. If the group can do this without the slides, the next modules are easy: path lookup creates these references, and file I/O uses them.
:::

## Quiz

1. A parent and its child read from an inherited descriptor. Do they see the same bytes?
2. `df` shows a full disk, `du` shows half of it. What do you suspect?
3. What is the difference between `i_nlink` and `i_count`?
4. Why does a negative dentry exist?
5. Why can a filesystem function not find the mount point from a dentry?

::: notes
Answers. 1: no, the offset is shared, so each byte goes to one of them. 2: deleted files that are still open, or files hidden under a mount point; search for "(deleted)" in /proc/*/fd. 3: i_nlink counts the names on disk, i_count the users in memory; the inode is destroyed when both are zero. 4: to answer "no such file" without asking the filesystem, for example when a shell or the dynamic linker searches a path list. 5: because one dentry can be visible through several mounts; only a struct path, or a struct file, says which one was used.
:::
