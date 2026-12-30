---
module: 03
title: Path lookup and the dentry cache
part: I
minutes: 105
slides: 18
labs: lab03
kernel: 7.4
---

## Goal: follow a path from string to dentry, with and without locks

After this module you can:

- describe the walk that `openat2()` does, function by function
- explain how a walk can finish without taking a lock or a reference
- predict when it must fall back, and what the fallback costs
- say which lock protects each change in a directory
- open a path supplied by an attacker without leaving a directory

**Path lookup is the most executed code of the VFS: every `open()`, `stat()`, and `exec()` goes through it.**

::: notes
The reference inside the kernel tree is Documentation/filesystems/path-lookup.rst, with the older path-lookup.txt that still explains RCU-walk well. Almost all of the code is in fs/namei.c and fs/dcache.c. The module goes from the outside to the inside: first the steps of one open, then the hash table and its synchronization, then the slow path, then the special cases: mounts, links, permissions, network filesystems, and changes to directories. The last part is about security, because a path is input from the user.
:::

## The walk turns a string into a mount and a dentry

`struct nameidata` in `fs/namei.c` holds the state of one walk:

| Field | Meaning |
|---|---|
| `path`, `inode` | where the walk is now |
| `last`, `last_type` | next component, with its hash; normal, `.`, or `..` |
| `root` | limit for `/` and `..` (chroot, or `openat2()` scope) |
| `flags` | `LOOKUP_RCU`, `LOOKUP_FOLLOW`, `LOOKUP_REVAL`, ... |
| `seq`, `next_seq` | value of `d_seq` for the current and the next dentry |
| `m_seq`, `r_seq` | values of `mount_lock` and `rename_lock` at the start |
| `stack`, `depth` | paths still to finish after each symbolic link |

**The walk starts from the root, the working directory, or a directory descriptor, and moves one component at a time.**

::: notes
path_init() chooses the starting point. The names are separated and hashed in one pass by hash_name(), which works on a machine word at a time. The hash is salted with the address of the parent dentry, so the same name in two directories lands in different buckets, and a user cannot easily build collisions. The nameidata structure lives on the stack of the system call, with room for two levels of links embedded; deeper nesting allocates a larger stack. In RCU mode the fields that end with seq replace the references that a normal walk would hold.
:::

## `openat2()`, step by step

```text
do_sys_openat2()                 build_open_flags(): check how->flags and how->resolve
└ do_file_open()                 up to three attempts
  └ path_openat()                allocate the struct file first
    ├ path_init()                starting point, sequence counts
    ├ link_path_walk()           every component but the last
    │ ├ may_lookup()             execute permission on the directory
    │ ├ hash_name()              next component
    │ └ walk_component()         lookup_fast(), or lookup_slow(); then step_into()
    ├ open_last_lookups()        last component; create it if O_CREAT
    ├ do_open()                  permission, O_TRUNC
    │ └ do_dentry_open()         f_op = i_fop, security hook, ->open()
    └ terminate_walk()           drop references, leave RCU
```

::: older
`do_file_open()` was called `do_filp_open()` in earlier kernels. Old kprobes and scripts must be updated.
:::

::: notes
The struct file is allocated before the walk, so that an allocation failure cannot happen after a file was created. The file descriptor itself is reserved around the whole operation and published only at the end, by fd_install(). The last component is special: open_last_lookups() may have to create it, so it takes the directory lock itself instead of using walk_component(). Other system calls use the same walk through filename_lookup() (stat, chmod), filename_parentat() (unlink, rename, mkdir), and user_path_at(). O_PATH stops before do_dentry_open() calls the filesystem.
:::

## One `openat2()`, warm and cold

![D03-1. Lookup of the last component: in the dentry cache, or read from the filesystem](../diagrams/mermaid/D03-1-openat-cold-warm.mmd)

::: notes
In the warm case the filesystem is not called until its open() method, and the walk takes its first references in complete_walk(). In the cold case the filesystem reads the directory to find an inode number, then the inode itself: two device reads if nothing is cached, more for a large directory. The lock on the directory is shared for a plain open, and exclusive with O_CREAT because the filesystem may have to add an entry. ext4 reads inode tables with readahead, which is why the second cold lookup in a directory is often cheap.
:::

## The dentry hash: lookup by parent and name

```c
/* fs/dcache.c, __d_lookup_rcu(), comments removed */
	hlist_bl_for_each_entry_rcu(dentry, node, b, d_hash) {
		unsigned seq;

		seq = raw_seqcount_begin(&dentry->d_seq);
		if (dentry->d_parent != parent)
			continue;
		if (dentry->d_name.hash_len != hashlen)
			continue;
		if (unlikely(dentry_cmp(dentry, str, hashlen_len(hashlen)) != 0))
			continue;
		if (unlikely(d_unhashed(dentry)))
			continue;
		*seqp = seq;
		return dentry;
	}
```

**One global table, no lock, no write to shared memory. The caller must check `seqp` before it trusts the result.**

::: notes
No write matters more than no lock: with a reference count, every open of /usr/lib/x would write to the cache lines of the dentries for / and usr on all CPUs, and the cost would grow with the number of CPUs. A rename in progress can hide an entry from this loop, which gives a false miss, never a wrong hit. d_lookup(), the locked version, handles that with rename_lock. If the parent has d_compare (case-insensitive names), a separate noinline function does the comparison. Changes to a bucket use a bit lock in the list head.
:::

## Four mechanisms make the lockless walk correct

| Mechanism | What it guarantees |
|---|---|
| **RCU** | memory of a dentry, inode, or mount is not freed during the walk |
| **`d_seq`** (sequence count) | name, parent, and inode were read as one consistent set |
| **`mount_lock`**, **`rename_lock`** (sequence locks) | no mount change; no rename that could break `..` |
| **lockref** | take a reference and check "not dead" in one atomic operation |

At each step: read the child and its `d_seq`, then check that the `d_seq` of the parent has not changed.

**RCU says "the memory is still there". The sequence count says "the content is still true".**

::: notes
Neither mechanism is enough alone. With RCU only, the walk could read half of an old name and half of a new one, or an inode pointer that belongs to a dentry already deleted. The hand-over-hand check in lookup_fast() and step_into() proves that the child was in the parent at one moment. A lockref packs the spinlock and the count in 8 bytes, so that cmpxchg can change the count only if the lock is free; dead dentries have a negative count. unlink and rename increment d_seq while they hold d_lock, so concurrent walks see a changed value and give up.
:::

## RCU-walk first, then ref-walk

![D03-2. The three attempts, and the switch in the middle of a walk](../diagrams/svg/D03-2-rcu-ref-walk.svg)

::: notes
do_file_open() and filename_lookup() both contain this sequence of attempts. The switch in the middle, try_to_unlazy(), is the common case: the walk went through /usr/share in RCU mode and misses on the last name. It takes references on what the walk holds, with legitimize_path() and legitimize_links(), and checks the sequence counts. A full restart happens only if something changed in between. LOOKUP_REVAL follows ESTALE, typically from NFS, when a cached name leads to a file that no longer exists on the server. RESOLVE_CACHED makes the walk fail with EAGAIN instead of blocking; io_uring uses it to try an open inline.
:::

## The slow path: ask the filesystem, once per name

1. `inode_lock_shared()` on the directory: many lookups can run in parallel
2. `d_alloc_parallel()`: add a new dentry marked **in lookup**, or find the one of another task and wait for it
3. `i_op->lookup(dir, dentry, flags)`: the filesystem searches the directory
4. Found: get the inode, then `d_splice_alias(inode, dentry)`. Not found: the same call with NULL
5. `d_lookup_done()`: wake the tasks that wait for this name

- `d_splice_alias()` keeps one dentry per directory: if the inode already has one, that one is moved
- An error such as `-EIO` is returned and **not** cached

::: notes
Before parallel lookups, i_rwsem was a mutex and a cold directory on a slow device serialized all its users. The in-lookup hash table ensures that two tasks that miss on the same name cause one call to the filesystem. i_dir_seq detects a dentry that was added between the check and the insertion. The alias rule matters for network filesystems and for file handles: open_by_handle_at() can create a disconnected directory dentry before anybody walks to it. If the move would create a loop, d_splice_alias() returns -ELOOP, which indicates a corrupted filesystem.
:::

## Negative dentries: caching "no such file"

- A failed lookup leaves a dentry with no inode: the next one costs no I/O
- Build tools, shells, and the dynamic linker look for the same missing names again and again
- `unlink()` also leaves one behind if nobody holds the file

Lookups by the lab 03 program: 1000 names that exist and 1000 that do not, each cold, then again:

```text
@lookups[new dentry]: 2000      the filesystem was asked: first pass only
@lookups[rcu miss]: 4000
@lookups[rcu hit]: 3005         second pass: both kinds, no call to ext4
@lookups[ref hit]: 10
```

::: warning
Names are user input. A program that looks up millions of random names fills memory with negative dentries. They are reclaimable, but reclaim takes time.
:::

::: notes
The counts are from dcache-lookups.bt in the lab VM; the comments are added. A miss counts twice, because d_alloc_parallel() repeats the lookup. The other 1000 hits come from the creation loop. The fifth field of /proc/sys/fs/dentry-state is the number of negative dentries on the LRU lists: 1007 after the run. A filesystem can refuse to cache negative answers: a network filesystem does it when it cannot be told that another client created the file, and d_delete() can ask for an unused dentry to be dropped at once. A lookup in RCU mode that finds a negative dentry returns ENOENT without leaving RCU mode. A create on a negative dentry reuses it, so no second lookup happens.
:::

## Crossing a mount point

![D03-3. A walk through a mount point and a symbolic link](../diagrams/svg/D03-3-two-mounts.svg)

::: notes
The dentry flag DCACHE_MOUNTED is only a hint: something is mounted here in at least one namespace. The hash table gives the answer for this parent mount. __follow_mount_rcu() does it without references, and checks m_seq against mount_lock afterwards; traverse_mounts() is the version with references. Several mounts can be stacked on one point, so both are loops. The same functions handle automount: DCACHE_NEED_AUTOMOUNT calls d_automount(), used by NFS for submounts and by autofs. d_manage() lets autofs hold a walk while its daemon expires a mount.
:::

## `..` and symbolic links are where walks get difficult

**`..`** depends on the mount and on the root:

- At the root of a mount, go to the mount point in the parent mount
- At `nd->root`, stay there: this is what confines `chroot`
- In a scoped `openat2()`, a rename or mount during the step gives `-EAGAIN`

**Symbolic links** are walked with an explicit stack, not by recursion:

- `i_link` (target in memory) can be read in RCU mode; otherwise call `->get_link()`
- At most **40** links in one walk (`MAXSYMLINKS`), then `-ELOOP`
- `fs.protected_symlinks`: in a sticky world-writable directory, follow only links owned by the follower or by the directory owner

::: notes
Fast symlinks on ext4 store the target in the inode itself, and i_link points to it, so a walk through them does not leave RCU mode. Longer targets are in the page cache: page_get_link() tries without blocking first. Magic links, such as /proc/PID/fd/N, do not contain a path: their get_link() calls nd_jump_link(), which sets the position directly to a mount and a dentry. They can therefore lead outside any directory, and O_PATH descriptors of another process, which is why openat2() has a flag to refuse them. Atime updates on links can also force the walk out of RCU mode.
:::

## Permissions are checked at every directory

`inode_permission()` runs, in this order:

1. Superblock and inode: read-only filesystem, immutable file, unmapped owner
2. `i_op->permission()`, or `generic_permission()`: owner, then POSIX ACL (Access Control List), then group, then others
3. If refused: `CAP_DAC_READ_SEARCH`, then `CAP_DAC_OVERRIDE`
4. Device cgroup, then the LSM hook (Linux Security Module: SELinux, AppArmor, ...)

- The walk needs only **execute** permission on directories: fast path when everybody has it and there is no ACL
- With an **idmapped mount**, the owner is translated before the comparison
- A missing execute bit gives `EACCES`; a missing name gives `ENOENT`

::: notes
Only one class applies: an owner without the read bit is refused even if others can read. LSM hooks can only restrict further, never grant. In RCU mode the check runs with MAY_NOT_BLOCK, and code that has to sleep, for example to read an ACL from disk, returns ECHILD; the result then triggers try_to_unlazy(). may_lookup() uses lookup_inode_permission_may_exec(), which skips most of the work for directories with mode 0111 and no ACL. Access checks at open time also apply to the file; reads and writes later check only the mode of the struct file and the LSM.
:::

## `d_revalidate()`: when the cache is not the authority

On a local disk, the VFS makes every change, so its cache is always right. On a server, other clients change names too.

| Filesystem | What `d_revalidate()` does |
|---|---|
| NFS | trusts the entry for the attribute cache time, or while it has a delegation; then asks |
| FUSE | trusts it for the `entry_timeout` that the server gave |
| overlayfs | asks the layers below |
| ext4, XFS | none for ordinary names |

Return value: 1 valid, 0 invalid (the dentry is dropped, a new lookup follows), negative for an error. `-ECHILD` means "I need to sleep, leave RCU mode".

**On a network filesystem, a warm path can still cost one round trip per component.**

::: notes
In 7.4 the method receives the parent inode and the name as arguments, because dentry->d_parent and d_name are not stable in RCU mode. d_weak_revalidate() is the version for a position reached by a jump, for example "." or a magic link: there is no name to look up again, only an inode to check. The exception on local filesystems is encryption: fscrypt_d_revalidate() drops a name that was cached in its encoded form once the key is available. The NFS mount options lookupcache and actimeo tune this behavior, see module 11.
:::

## Which lock protects a change in a directory?

| Operation | Locks, in order |
|---|---|
| lookup | directory `i_rwsem` shared |
| create, mkdir, link | directory exclusive |
| unlink, rmdir | directory exclusive, then the victim |
| rename in one directory | directory exclusive, then the files involved |
| rename between directories | `s_vfs_rename_mutex`, ancestor directory, then the other, then the files |

- Before the locks: `mnt_want_write()`, so that a remount read-only cannot slip in
- `rename_lock` is held only for the final `d_move()`

**The filesystem never locks directories itself: the VFS has done it before the call.**

::: notes
The full rules and the proof that they cannot deadlock are in Documentation/filesystems/directory-locking.rst. A rename between directories needs the per-superblock mutex because the relation "is an ancestor of" must not change while the VFS checks for loops: moving /a into /a/b must fail. Non-directories are locked in the order of their addresses. In 7.4, kernel users such as overlayfs and nfsd call start_creating(), start_removing() and start_renaming(), which hide the locking. Lockdep knows the classes I_MUTEX_PARENT and I_MUTEX_CHILD: the debug kernel reports a wrong order at the first occurrence.
:::

## A path is a question, a descriptor is an answer

**TOCTOU** (time of check to time of use): between `stat(path)` and `open(path)`, the path can change. Use descriptors and `openat2()`:

| `how.resolve` | Refuses |
|---|---|
| `RESOLVE_BENEATH` | any step above the starting directory: `EXDEV` |
| `RESOLVE_IN_ROOT` | nothing: treats the directory as `/`, like `chroot` |
| `RESOLVE_NO_SYMLINKS` | all symbolic links: `ELOOP` |
| `RESOLVE_NO_MAGICLINKS` | links such as `/proc/PID/fd/N` |
| `RESOLVE_NO_XDEV` | mount crossings: `EXDEV` |

`O_PATH` gives a descriptor that names a place without opening it: for `openat()`, `fstat()`, `execveat()`, or to pass to another process.

::: security
Checking a path string for `..` is never enough. Links and concurrent renames defeat it.
:::

::: notes
RESOLVE_BENEATH and RESOLVE_IN_ROOT cannot be combined. Both also refuse magic links. With a scoped lookup, handle_dots() compares m_seq and r_seq again after each "..": if a rename or a mount happened anywhere in the system, the call can return EAGAIN and the program should retry. Container runtimes, archive extractors and file servers are the typical users. O_PATH needs no read permission on the file itself, only search permission on the path, and it does not call the open() method, so it is safe on a device node with side effects.
:::

## Lab 03: the price of a lookup

**Objective:** measure lookups with a cold, a warm, and a negative dentry.

1. Complete `labs/lab03/start/lookup.c`: put the caches in the right state before each measurement
2. Run it on ext4 with the perf kernel, and build the table
3. Watch `/proc/sys/fs/dentry-state` before and after
4. Count lookups in RCU mode: `bpftrace src/11-tracing/dcache-lookups.bt -c './lookup DIR' lookup`
5. Latency by path: `open-latency.bt`

**Expected result:** warm and negative lookups cost about the same. The first lookup of a name costs more, and the average cold lookup hides a few very slow ones.

::: notes
Allow 40 minutes. The median of the cold case can be surprisingly low: one block of directory entries and one block of inodes serve many names, so only a few lookups wait for the device; the 99th percentile shows them. This is a good occasion to discuss why an average is a poor summary of a cache. The first miss for a missing name also needs no device access if the directory block is already cached, but it still runs the filesystem code. Use the perf kernel: KASAN and lockdep make the warm case many times slower.
:::

## Key takeaways

- A warm walk takes no lock and writes no shared memory until its end
- RCU keeps memory valid; sequence counts keep the content consistent
- A miss leaves RCU mode in place; only a conflict restarts the walk
- The result of a lookup is a mount and a dentry, never a dentry alone
- The VFS locks directories; the filesystem only edits them
- For untrusted paths, use `openat2()` with `RESOLVE_BENEATH`

::: notes
If time allows, take one real path, such as the one printed by "realpath /proc/self/exe", and ask the group to count: how many components, how many mount crossings, how many links, how many permission checks, and how many references taken in the warm case. The answer to the last question surprises everyone: only the final mount and dentry. Then ask what changes if one directory on the way has an ACL that is not cached, or if one component is on NFS.
:::

## Quiz

1. Why does RCU-walk avoid reference counts, and not only locks?
2. The kernel finds a name in RCU mode, but `d_seq` has changed. What happens?
3. Two tasks open the same missing file at the same time, on a cold cache. How many calls to `->lookup()`?
4. Which error does a walk return after 41 symbolic links?
5. A service opens `uploads/` + a name from the network. Which call is safe?

::: notes
Answers. 1: a reference count is a write to shared memory; on many CPUs the cache line of "/" would become a bottleneck even without contention for a lock. 2: the step fails with ECHILD, and the walk restarts from the beginning in ref-walk mode. 3: one; the second task finds the dentry in the in-lookup table and waits for its result. 4: ELOOP. 5: openat2() on a descriptor of uploads/ with RESOLVE_BENEATH, often with RESOLVE_NO_SYMLINKS as well; checking the string for ".." does not protect against links or races.
:::
