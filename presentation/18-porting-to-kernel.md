---
module: 18
title: Porting a FUSE filesystem to the kernel
part: V
minutes: 180
slides: 32
labs: lab18
kernel: 7.4
---

## tinyfs moves into the kernel, and its disk image does not change

In Module 17, tinyfs was a process. Now it becomes a module, `tinyfs.ko`, for the **same image**.

By the end of this module, you can:

- decide whether a FUSE filesystem deserves a port;
- map each FUSE request to the VFS method that replaces it;
- let the page cache do the work with one function, `get_block()`;
- choose a lock order, and read a lockdep report;
- prove that two implementations are equivalent.

The code: `src/07-tinyfs-kernel/`, four steps, each one a complete module.

::: notes
The format is defined once, in src/04-tinyfs-common/tinyfs_format.h, and both versions include it. The kernel version uses buffer heads and get_block(), like fs/minix and fs/ext2 in 7.4, because that path is short and shows every decision. A new filesystem should use iomap instead; the end of the module explains the difference. Read fs/minix next to these sources: it solves the same problems, with thirty years of compatibility. All outputs come from the lab VM with the 7.4 debug kernel: KASAN, lockdep, DEBUG_ATOMIC_SLEEP, and kmemleak are on. The module was never loaded outside a VM, and yours should not be either.
:::

## Port only when a measurement asks for it

| Question | Stay in FUSE | Port |
|---|---|---|
| Performance | caches or passthrough are enough | the round trip is the measured limit |
| Failure | a crash stops one process | a bug stops or corrupts the machine |
| Boot | mounted late, by a service | needed as root, or early |
| Memory pressure | the server itself needs memory | runs inside reclaim, by strict rules |
| Attack surface | parses images without privileges | parses images in kernel mode |
| Maintenance | stable protocol and library | interfaces change at each release |
| License | any | GPL-compatible, for most symbols |

::: embedded
On a product with a fixed kernel, a port costs less to maintain, until the next kernel upgrade.
:::

::: notes
Start from the cheap steps: longer timeouts, keep_cache, the writeback cache, and passthrough, all in Module 16. If the workload is dominated by data in the page cache, FUSE is already close to a kernel filesystem, because cached reads never reach the server. If it is dominated by small metadata operations or fsync(), each one is a round trip, and that is where a port pays. The memory question is subtle. A FUSE server that allocates memory while the kernel waits for it to clean dirty pages can deadlock; this is why FUSE limits its dirty pages. A kernel filesystem runs in the same situation but obeys rules that lockdep can check.
:::

## The server disappears, and so do two copies of the data

![D18-1. Before: the application, the FUSE driver, and the server process. After: one module called by the VFS. The disk image is the same](../diagrams/graphviz/D18-1-before-after.dot)

::: notes
Follow a read that misses every cache. Before: the application enters the kernel, the FUSE driver queues a request and wakes a server thread, the server enters the kernel again to read the image, and the answer takes the same way back. The same data can be in memory twice, once in the page cache of the FUSE file and once in the page cache of the image. After: one system call, function calls, and one bio. Data goes from the device to the page cache of the file. Only metadata uses the buffer cache of the block device. Another change is less visible: the server had one lock and few threads, and the kernel version is called by every task of the machine at the same time.
:::

## The rules are different on the other side

| In the server | In the module |
|---|---|
| `malloc()`, files, threads, libraries | `kzalloc_obj()`, slab caches, kernel helpers only |
| 8 MiB of stack | 16 KiB on x86-64, shared with VFS, block layer, and driver |
| `pread()` returns an error | `sb_bread()` returns NULL; completion runs in another context |
| one lock for everything | concurrency by default, with a lock order |
| the kernel keeps the page cache | you decide what is dirty, and what is freed when |
| a crash: `ENOTCONN`, restart | a crash: an oops, locks stay held, reboot |
| `disk.c`: bitmaps, extents, directories | `alloc.c`, `map.c`, `dir.c`: same algorithms |
| `server.c`: replies, `nlookup` | `super.c`, `inode.c`, `namei.c`, `file.c`: VFS methods |

::: notes
The split of the user-space version was made for this day. disk.c knows nothing of FUSE, so its algorithms move almost unchanged: compare tfs_map_create() in disk.c with allocate_run() and insert_extent() in map.c. server.c is replaced. One user-space convenience does not survive: the server maps all metadata with mmap() and changes it in place. The kernel module reads metadata blocks with sb_bread() in fs/buffer.c, gets a struct buffer_head, changes b_data, and calls mark_buffer_dirty(). Stack use matters: a path can go through the VFS, tinyfs, device mapper, and a driver, and reclaim can add another filesystem on top. A 4 KiB block on the stack, as op_readlink() has, is not acceptable.
:::

## Step 0: hellofs shows the frame without the disk

<!-- include: src/06-hellofs-kernel/hellofs.c:138-141 lang=c -->
<!-- include: src/06-hellofs-kernel/hellofs.c:155-165 lang=c -->

- `get_tree_nodev()`: no device. tinyfs uses `get_tree_bdev()` at the same place
- libfs supplies directories, lookup, and `statfs`: no storage, no work

::: notes
hellofs builds its two inodes at mount time and pins their dentries, so the dentry cache is the filesystem. There is no lookup method of its own, no readdir, and no writeback. Module 05 explains each table, and src/06-hellofs-kernel/test.sh checks the module. Two things in this excerpt stay the same in tinyfs. The context exists before the superblock and holds the parsed options. And the free method runs in all cases, so it must handle a context whose private data has moved to a superblock: sget_fc() in fs/super.c clears fc->s_fs_info in that case. tinyfs avoids the question: it allocates its superblock data in fill_super().
:::

## Each request about names and inodes has a method

| FUSE request | Kernel VFS method | What the port adds |
|---|---|---|
| `INIT` | `init_fs_context`, `get_tree`, `fill_super` | options, block size, bitmaps loaded and checked |
| `LOOKUP` | `inode_operations.lookup` | `iget_locked()`, `d_splice_alias()` |
| `FORGET` | `super_operations.evict_inode` | page cache emptied before blocks are freed |
| `GETATTR` | `getattr`, default: `generic_fillattr()` | nothing: the inode is the cache |
| `SETATTR` | `setattr` | `setattr_prepare()`, `truncate_setsize()`, freeing blocks |
| `CREATE`, `MKDIR`, `SYMLINK` | same names | `d_instantiate_new()`, link counts |
| `UNLINK`, `RMDIR`, `RENAME` | same names | link counts; the VFS already holds the directory locks |
| `READDIR` | `file_operations.iterate_shared` | `dir_emit()`, stable positions |

::: notes
Read the table from left to right with server.c open. The FUSE driver in the kernel implements the methods of the middle column by sending the request of the left column, so the port removes a translation; it does not add one. Two rows have no code in tinyfs. Without a getattr method, vfs_getattr_nosec() in fs/stat.c calls generic_fillattr(). A directory without a setattr method gets simple_setattr() from notify_change() in fs/attr.c. For regular files that default is a trap: it changes i_size but frees no block, so step 2 refuses a size change, and step 3 implements it.
:::

## Requests about data mostly become calls to generic code

| FUSE request | Kernel VFS method | What the port adds |
|---|---|---|
| `READ` | `read_iter`, `read_folio`, `readahead` | block mapping only; the page cache copies |
| `WRITE` | `write_iter`, `write_begin`, `write_end`, `writepages` | dirty folios, asynchronous writeback |
| (none) | `mmap_prepare`, `page_mkwrite` | holes under a shared mapping |
| (none) | `write_inode`, `sync_inode_metadata` | the inode goes to its table block |
| `FSYNC` | `file_operations.fsync` | data, inode, bitmaps, then device flush |
| `STATFS` | `super_operations.statfs` | free counters |
| (none) | `sync_fs`, `reconfigure`, `show_options` | sync, remount, `/proc/mounts` |
| `DESTROY` | `put_super`, `kill_sb` | clean flag, buffers released |

::: notes
The rows marked none are the real work of the port. The FUSE server never sees a dirty page: the kernel has it, and sends WRITE when it wants. In a kernel filesystem, that moment is yours. writepages starts I/O and returns; the completion comes later, and errors must reach the next fsync(). In the same way, the server's inode table was a memory mapping that the kernel wrote back by itself; now the VFS keeps a list of dirty inodes, and calls write_inode() for each of them. In 7.4, write_inode() only copies the inode into its buffer, and a separate method, sync_inode_metadata(), waits for that buffer when fsync() asks for it: see __writeback_single_inode() in fs/fs-writeback.c.
:::

## Port in steps, and give each step a test that can fail

![D18-4. Five port steps, each with the test that must pass before the next step starts](../diagrams/graphviz/D18-4-port-steps.dot)

::: notes
Each step directory builds a complete module with the name tinyfs, so load one at a time. The order is not free. Reading first gives a strong test at once: the FUSE version writes the images, and the module must show the same tree. Names come before data, because a directory is written through the same page cache path as a file but with simpler rules: no user memory, no holes, no mmap(). fsync() and remount come last because they describe the state that the other steps create. diff -u step2 step3 shows what each step adds; the files keep their names. The gates are scripts in tests/: tinyfs-kernel.sh, tinyfs-interop.sh, and tinyfs-crafted.sh.
:::

## Step 1: fill_super() turns a device into a superblock

<!-- include: src/07-tinyfs-kernel/step1/super.c:131-143 lang=c -->

::: notes
The excerpt is from step 1, which cannot write, so it sets SB_RDONLY itself; without that line, a write() would find no method and fail with EINVAL instead of EROFS. Before it, fill_super() allocates tinyfs_sb_info, sets the block size with sb_set_blocksize(), and reads block 0. s_op must be set before the first iget_locked(), because alloc_inode() needs it. s_maxbytes protects every later computation: the VFS refuses offsets beyond it. s_time_gran = 1 announces nanoseconds. If fill_super() fails, put_super() is not called, since s_root is NULL: generic_shutdown_super() in fs/super.c tests it. The function must therefore undo its own work, with the usual chain of labels. d_make_root() consumes the inode reference even when it fails.
:::

## Every field from the disk is a request from a stranger

<!-- include: src/07-tinyfs-kernel/step1/inode.c:41-53 lang=c -->

- 64-bit sums: `phys + len` in 32 bits wraps to a small number and passes the test
- Checked **once**, before the inode is visible; directory entries at **each** use

::: security
An image from a USB stick is input from an attacker, parsed in kernel mode.
:::

::: notes
Compare the two places. An inode is copied to memory and checked, and nobody reads the disk version again until the inode is evicted: check it once in tinyfs_iget(). A directory block stays in the page cache and can be read again from the device after reclaim, so check_dirent() in dir.c runs for every entry each time. The layout is a third case: tinyfs_check_super() computes the positions from two counts and compares them with the stored ones, so no crafted position survives. A test of this kind has to say what happens next: here -EFSCORRUPTED, printed as "Structure needs cleaning", an error flag in the superblock, and with errors=remount-ro no more writes. Mounting such media needs a policy too: Module 19.
:::

## iget_locked() gives one inode to all who ask

<!-- include: src/07-tinyfs-kernel/step1/inode.c:93-104 lang=c -->

1. In the cache: returned with one more reference
2. Not in the cache: a new inode with `I_NEW`; other tasks that ask for it **wait**
3. Fill it, then `unlock_new_inode()`; or `iget_failed()`: they all get an error

::: notes
The FUSE server had no such problem: its inode table was memory, and one lock protected it. Here, two tasks can look up the same name at the same moment, and both must get the same struct inode, or the page cache would exist twice. iget_locked() in fs/inode.c inserts the new inode in the hash table before it is filled, marked I_NEW. The second task finds it, sleeps in wait_on_new_inode(), and sees a complete inode. Everything that can fail must happen before unlock_new_inode(). In 7.4 the state is read with inode_state_read_once(), not with inode->i_state: struct inode_state_flags hides the field so that direct access does not compile. Creation has its own variant: insert_inode_locked(), then d_instantiate_new().
:::

## Three VFS objects, two private structures, and pinned buffers

![D18-2. tinyfs kernel objects: the superblock and its private data, the inode embedded in tinyfs_inode_info, the page cache, and the pinned metadata buffers](../diagrams/mermaid/D18-2-kernel-objects.mmd)

::: notes
struct inode is embedded, not pointed to: one allocation from the tinyfs_inode slab cache serves both, and container_of() in TINYFS_I() goes from the VFS object to the private one. This is why alloc_inode and free_inode are methods. free_inode runs after an RCU grace period, because path walk can still look at the inode without a reference; tinyfs_exit() calls rcu_barrier() before it destroys the cache. The extents are copied in CPU byte order: get_block() runs for each block and must not read the disk. The two bitmaps stay pinned in memory while the filesystem is mounted, 32 KiB for each GiB. That costs memory, and it removes a class of deadlocks: allocating a block never needs to read.
:::

## Step 2: create() is one inode, one entry, and one publication

<!-- include: src/07-tinyfs-kernel/step2/namei.c:29-41 lang=c -->

- The VFS holds the directory's `i_rwsem`, has checked permissions, and found no such name
- `d_instantiate_new()` publishes: from here on, other tasks can open the file

::: notes
The FUSE server repeated checks that the VFS had made: does the name exist, does the directory still exist. Here the lock makes them unnecessary: vfs_create() in fs/namei.c calls the method with i_rwsem held for writing on the directory, on a negative dentry. The failure path shows the reward of a good eviction method. clear_nlink() says that no name exists, discard_new_inode() drops the only reference, and tinyfs_evict_inode() frees the number and any block. mkdir() differs in one way: in current kernels the method returns a struct dentry pointer, NULL for "the dentry you gave me", or ERR_PTR(). Documentation/filesystems/porting.rst explains why: NFS can find that another dentry already exists.
:::

## FORGET becomes eviction, and the order is strict

<!-- include: src/07-tinyfs-kernel/step4/inode.c:251-265 lang=c -->

::: notes
iput_final() in fs/inode.c calls this when the last reference is gone: the last close() of an unlinked file, or reclaim of an unused inode. nlookup is gone; i_count and i_nlink replace it. The order: first the page cache, since a dirty folio written after its block was given to another file would corrupt that file. Then the blocks, then the inode on disk, and last the number: as soon as the bit is clear, another task can create an inode with it. sb_start_intwrite() protects against freezing. The VFS takes freeze protection for system calls that write, but close() is not one of them. After errors=remount-ro, an unlinked inode is not freed: it stays as an orphan, which tinyfsck.py reports as a warning.
:::

## rename() writes the new name before it removes the old one

1. Find the old entry; check link counts, and that a target directory is empty
2. Write the **new** entry: a free slot, or the target's slot with another inode number
3. Clear the **old** entry
4. Update link counts: target, old parent, new parent

A crash between 2 and 3 leaves two names for one inode. The other order could leave none.

| The VFS has already | in `fs/namei.c` |
|---|---|
| locked both directories, and the inodes | `lock_rename()`, `vfs_rename()` |
| refused to move a directory below itself | `lock_rename()` finds the common ancestor |
| compared types, handled `RENAME_NOREPLACE` | `may_delete_dentry()`, lookup of the target |

::: notes
tinyfs_rename() is in step2/namei.c. Every method that does not know a flag must refuse it: flags & ~RENAME_NOREPLACE gives -EINVAL, otherwise RENAME_EXCHANGE would silently behave like a plain rename and destroy a file. The order of the writes in memory is not the order on the disk: tinyfs has no journal, and two directory blocks are written when writeback chooses. After a power cut, a rename between two directories can therefore show both names, or none if only the second block was written. ext4 puts both changes in one journal transaction. tinyfsck.py detects the first case, because the link count no longer matches. Module 02 presents the locks; Documentation/filesystems/directory-locking.rst proves that they cannot deadlock.
:::

## Step 3: get_block() is the only question the page cache asks

<!-- include: src/07-tinyfs-kernel/step3/map.c:120-133 lang=c -->

::: notes
Above this excerpt, the function looks the block up with i_map_sem held for reading; nearly every call ends there. The answer is in the buffer_head argument: b_bdev, b_blocknr, and BH_Mapped through map_bh(), and b_size for the length of the run, which lets mpage build large bios. If the block is a hole and create is set, it must take the lock for writing. Between up_read() and down_write() another task can have filled the hole, so the lookup is repeated: skip this and the file has two extents for one block. set_buffer_new() is a security matter: it tells fs/buffer.c that the block holds old data, so the part that the caller does not write is cleared. The merge logic is in insert_extent(), the policy in tinyfs_alloc_blocks().
:::

## A write ends in the page cache; the disk comes later

![D18-3. write() in tinyfs: allocation in write_begin(), then writeback through mpage and the block layer to ramblk](../diagrams/mermaid/D18-3-write-path.mmd)

::: notes
Compare with D17-3. tinyfs supplies five small functions around generic code: write_begin calls block_write_begin(), write_end calls generic_write_end(), writepages calls mpage_writepages(), and read_folio and readahead call their mpage equivalents, all with tinyfs_get_block as an argument. In 7.4, write_begin and write_end receive a const struct kiocb pointer, which is NULL when page_symlink() calls them. Blocks are allocated in write_begin(), so ENOSPC reaches the application. ext4 and XFS delay the allocation until writeback: better placement, more work. The price of early allocation without unwritten extents is visible after a power cut: the inode can point to a block whose data was never written, and the file shows old data, as in ext2.
:::

## The end of the file is where simple filesystems leak data

| Situation | Danger | Answer in `file.c` |
|---|---|---|
| `write()` fails after allocation | blocks beyond `i_size` | `tinyfs_write_failed()` frees them |
| truncate to the middle of a block | old bytes return when the file grows | `block_truncate_page()` clears the tail |
| a store through `mmap()` after `i_size` | the bytes become data when the file grows | `tinyfs_clear_tail()` before growth |
| truncate while a fault or readahead runs | a page maps a freed block | `invalidate_lock` around both |
| the inode is written during a `write()` | an extent beyond the size, on disk | `tinyfs_write_inode()` cuts it |

One rule covers them: **bytes after `i_size` are zero, blocks after `i_size` do not exist**.

::: notes
The rule is part of the format, and tinyfsck.py checks it. A shared mapping covers whole pages, so an application can store after the end of the file; POSIX says that these bytes never reach the file. Writeback clears them: mpage_write_folio() in fs/mpage.c calls folio_zero_segment(). But the page in memory keeps them, and a later write beyond the end makes them visible. ext4 has ext4_block_zero_eof() for this. The option --dirty-tail of tests/difftest.py plays this case. filemap_invalidate_lock() is taken shared by faults and readahead, and exclusive by truncate, from before the page cache is emptied until the blocks are free. ext2_setsize() has the same sequence. Without it, a reader could map a block, lose the CPU, and read another file's data.
:::

## mmap(): a store to a hole must be able to fail

<!-- include: src/07-tinyfs-kernel/step4/file.c:170-182 lang=c -->

`page_mkwrite` runs at the first store to a clean page. On a full disk, the process gets `SIGBUS`.

::: notes
With generic_file_mmap_prepare() everything seems to work, and fs/ext2 uses it in 7.4. The page becomes dirty without a word to the filesystem, and a hole is filled during writeback. If the disk is full then, the data is lost; the error is reported by the next fsync(), if there is one. page_mkwrite moves the allocation to the fault. The lock order is that of this path: mmap_lock, then freeze protection, invalidate_lock, folio lock, i_map_sem. vmf_fs_error() converts an errno into a fault code, and -EFAULT from block_page_mkwrite() means that the folio was truncated in the meantime: the fault is tried again. The method mmap_prepare replaces mmap: it receives a struct vm_area_desc, because the VMA does not exist yet. Documentation/filesystems/mmap_prepare.rst describes it.
:::

## Step 4: fsync() promises data, inode, bitmaps, then a flush

<!-- include: src/07-tinyfs-kernel/step4/file.c:198-208 lang=c -->

| | FUSE server | Kernel module |
|---|---|---|
| Mechanism | `fsync()` on the image | three explicit parts, then a flush |
| Also written | everything else in the image | bitmaps only |
| Name of a new file | durable too, by accident | needs `fsync()` on the **directory** |

::: notes
simple_fsync_noflush() in fs/libfs.c writes and waits for the data, then calls sync_inode_metadata(), which ends in write_inode() and in the sync_inode_metadata() method of tinyfs. Step 3 uses simple_fsync(), which adds only the flush. For ext2 that is enough: e2fsck rebuilds the bitmaps. tinyfs has no repair tool, so a bitmap that says "free" for a block in use would be fatal: the block could be given away twice. Step 4 writes the bitmaps too. The last row is a real difference between the two versions. Applications must not rely on the accident: write, fsync() the file, then fsync() the directory. The flush is needed because the device has a volatile cache; the power cut of ramblk, in tests/tinyfs-kernel.sh, proves that it is sent.
:::

## The clean flag is a promise with two flushes

<!-- include: src/07-tinyfs-kernel/step4/super.c:71-82 lang=c -->

- **Mount** read-write: clear the flag, wait. **Unmount**: write all, flush, set the flag, flush
- `remount,ro` follows the unmount path; `remount,rw` follows the mount path
- `statfs` returns counters from memory; the ones on disk are hints, counted again at mount

::: notes
If the flag reached the disk before the data that it describes, a power cut in between would leave an image that claims to be clean and is not. tinyfs_reconfigure() needs care because the VFS does the generic part: reconfigure_super() in fs/super.c calls the method first, then changes SB_RDONLY. Without a method, the VFS would accept remount,rw on a filesystem that is not prepared for it: this is why step 1 has a reconfigure() that only sets SB_RDONLY again. An image with recorded errors can be mounted read-only, but not switched to read-write after an error in the same mount. show_options prints errors=remount-ro when it is not the default, so that /proc/mounts can be used to repeat the mount.
:::

## Step 5: write the lock order down before the first deadlock

| Order | Lock | Protects | Taken by |
|---|---|---|---|
| 1 | `i_rwsem` | names, file size, `write()` | VFS |
| 2 | `invalidate_lock` | page cache against truncate | `mm/filemap.c`, tinyfs |
| 3 | folio lock | one folio | page cache, writeback |
| 4 | `i_map_sem` | extents of one inode | tinyfs |
| 5 | `s_alloc_lock` | bitmaps, counters | tinyfs |

Under 4 and 5: **no memory allocation, no metadata read**. Reclaim can need the same locks.

::: notes
The table is the header comment of step4/tinyfs.h; mm/filemap.c starts with a similar comment for the whole kernel. Locks 1 to 3 are given: they are held when the VFS calls. A method that takes lock 1 inside get_block() deadlocks, because writeback holds a folio and truncate holds i_rwsem while it waits for folios. The rule about memory is the same problem in another form. kmalloc(GFP_KERNEL) can start reclaim; reclaim can evict an inode of tinyfs, and eviction takes i_map_sem. If the caller holds that lock already, it waits for itself. Two solutions exist: GFP_NOFS through memalloc_nofs_save(), or no allocation at all. tinyfs uses the second: the extents are inside the inode, and the bitmaps are pinned.
:::

## lockdep reports the deadlock that did not happen

`make -C src/07-tinyfs-kernel/step4 WRONG_LOCK_ORDER=y`, then write and truncate a file (report shortened):

```text
WARNING: possible circular locking dependency detected
truncate/968 is trying to acquire lock:
ffff888004578c78 (&ti->i_map_sem){++++}-{4:4}, at: tinyfs_truncate_blocks+0x98/0x400 [tinyfs]
but task is already holding lock:
ffff88800761c0a0 (&sbi->s_alloc_lock){+.+.}-{4:4}, at: tinyfs_truncate_blocks+0x90/0x400 [tinyfs]
-> #1 (&sbi->s_alloc_lock){+.+.}-{4:4}:
       __mutex_lock+0x1a2/0x2530
       tinyfs_alloc_blocks+0xd7/0x6b0 [tinyfs]
       tinyfs_get_block+0x747/0x1610 [tinyfs]
       __block_write_begin_int+0x36e/0x12e0
       change_dir+0xab/0x7b0 [tinyfs]
       tinyfs_add_entry+0xf0/0x160 [tinyfs]
       tinyfs_create+0x39/0x90 [tinyfs]
```

Read it from the bottom: chain #1 is the order seen **before**, the top is the order of **now**.

::: notes
Real output of the 7.4 debug kernel, shortened: tests/tinyfs-steps.sh builds the variant and requires the report. Nothing hung, and the two operations did not even use the same inode: chain #1 allocated a block for a directory, and the truncate worked on a file. lockdep works with classes, one for each place that initializes a lock, so one execution of each order is enough. The option exchanges two lines in tinyfs_truncate_blocks(). Can it deadlock? Today no: i_rwsem and invalidate_lock separate the two paths for one file. That is a proof on paper, and it ends with the next caller of get_block(). After its first report lockdep switches itself off, so correct the report, then test again.
:::

## A damaged image must produce an error, never an oops

`tests/craft.py` makes 39 images with one defect each. Result of the module, on the debug kernel:

| Defects | Examples | Detected | Result |
|---|---|---|---|
| 13 of the super block, bitmaps, root | layout, huge counts, root is a file | at mount | mount refused |
| 17 of an inode | size, extents that wrap or leave the data area | by `iget` | `EUCLEAN` |
| 5 of a directory entry | empty name, `/` in a name, invalid inode number | by `check_dirent()` | `EUCLEAN` |
| 4 between objects | block used twice, directory loop, low link count | only by `tinyfsck.py` | no crash |

::: security
"No oops" is the requirement. A mount cannot find every inconsistency: that is the work of `fsck`.
:::

::: notes
tests/tinyfs-crafted.sh mounts each image and then reads, lists, writes, and removes what it finds; the FUSE version gives the same 39 results. The test also runs tinyfsck.py on each image, because a defect that the checker does not see is an error of the checker. This found one: the first version of the checker accepted a file size above the maximum. The last row costs too much for a mount: finding a block with two owners needs all inodes in memory. The module only has to survive it: tinyfs_free_blocks() reports a block that is already free, and drop_nlink() is not called on a count of zero. This list is written by hand; a fuzzer finds the cases that nobody thought of. Module 19 uses syzkaller for that.
:::

## Equivalence is proved by taking turns on one image

`tests/tinyfs-interop.sh`: one image, two writers in turns, and the checker after each mount:

```text
== round 3: write with kernel
difftest: seed 106, 1500 operations, 133 objects at the end: identical
/tmp/tinyfs/img: 599 inodes, 2202 data blocks, 0 errors, 0 warnings: consistent
== round 3: read with fuse
difftest: 641 objects are identical
== round 3: read with kernel
difftest: 641 objects are identical
```

| Witness | Finds |
|---|---|
| Reference (tmpfs), same operations | wrong results, errno, contents |
| The other implementation | a private interpretation of the format |
| `tinyfsck.py`, no shared code | lost blocks, wrong counts, data after the end |

::: notes
tests/difftest.py makes random operations, on names, data, truncation, mmap(), and links, on a reference directory and on tinyfs. It compares each result or errno, then the two trees. A failure prints a seed, and the same seed gives the same sequence again. The operations of one round change files that the other version wrote. In tests/tinyfs-kernel.sh the same tool runs four times in parallel, with sync and drop_caches, so that lockdep and KASAN see writeback and reclaim. What the tool cannot show: races that need exact timing, and behavior after a crash. For the second, tests/tinyfs-kernel.sh cuts the power of ramblk. For a real filesystem, run fstests as well: it holds twenty years of bugs that others have already made.
:::

## The port pays where each operation was a round trip

![D18-5. Throughput of the FUSE server with default settings and with all caches, relative to the kernel module, for eight workloads in the lab VM](../diagrams/svg/D18-5-fuse-kernel-performance.svg)

::: notes
Data from bench.sh on the perf kernel, stored in results/tinyfs/; compare the bars, not the absolute values. Create and unlink gain most, with FUSE at 4 to 6% of the kernel rate: each one is at least one request to one server thread, and no cache can avoid it. Warm stat() gains nothing, because the dentry and inode caches answer in both cases. Cached reads depend on one flag: without keep_cache, FUSE drops the page cache of a file at each open(). fsync() gains little: FUSE reaches 81 to 88% of the kernel rate, with a wide spread between runs (54 to 90%). fsync-trace.sh counts the block requests of 100 overwrites with fsync(): two writes and one flush for each, in both versions, so the device sets the speed. Two traps of this benchmark: fio drops the cache of its file unless invalidate=0, and drop_caches does not drop metadata that the server keeps mapped, so a cold test needs a new mount.
:::

## iomap would replace the per-block question by a range

```c
/* sketch, not in src/: the same answer as tinyfs_get_block(), for a whole range */
static int tinyfs_iomap_begin(struct inode *inode, loff_t pos, loff_t length,
		unsigned int flags, struct iomap *iomap, struct iomap *srcmap)
{
	/* one lookup under i_map_sem gives phys and len */
	iomap->bdev = inode->i_sb->s_bdev;
	iomap->offset = (u64)lblk << TINYFS_BLOCK_BITS;
	iomap->length = (u64)len << TINYFS_BLOCK_BITS;
	iomap->type = mapped ? IOMAP_MAPPED : IOMAP_HOLE;
	iomap->addr = mapped ? (u64)phys << TINYFS_BLOCK_BITS : IOMAP_NULL_ADDR;
	return 0;
}
static DEFINE_IOMAP_ITER_NEXT(tinyfs_iomap_next, tinyfs_iomap_begin);
```

Gains: large folios, direct I/O, `SEEK_HOLE`, `FIEMAP`, no `buffer_head` for data.

::: notes
This is a sketch that was not compiled. With get_block(), write_begin() runs for each page, and each block of a cached page can carry a struct buffer_head. With iomap, the filesystem answers once for a range, and iomap copies as many folios as the range allows. In 7.4 the functions of fs/iomap/ take one callback, of type iomap_iter_next_fn; the macro builds it from the older begin and end pair, and fs/ext2/inode.c uses it for direct I/O. A complete conversion also needs write-back operations, FMODE_CAN_ODIRECT, and a decision about stale data: allocate at writeback, or mark new extents as unwritten until the I/O completes. The format of tinyfs has no such mark, so a modern port would start with a new format version. Module 05 compares the two models.
:::

## Out-of-tree code pays rent at every release

| Interface | Before | In 7.4 | Changed between |
|---|---|---|---|
| Mount entry | `.mount` | `init_fs_context` only | 6.18 and 7.0 |
| First argument of `create`, `mkdir`, … | `struct user_namespace *`, then `struct mnt_idmap *` | `const struct mnt_idmap *` | 6.1 and 6.6; 7.3 and 7.4 |
| `create` | `bool excl` argument | no argument | 7.2 and 7.3 |
| `mkdir` | returns `int` | returns `struct dentry *` | 6.12 and 6.18 |
| `write_begin`, `write_end` | `struct file *` | `const struct kiocb *` | 6.12 and 6.18 |
| `writepage` | present | removed, `writepages` only | 6.12 and 6.18 |
| File mapping | `mmap` | `mmap_prepare`; `mmap` still exists | 6.12 and 6.18 |
| iomap | `iomap_begin`, `iomap_end` | one callback, no `struct iomap_ops` | 7.2 and 7.4 |

::: notes
The table was checked against include/linux/fs.h and iomap.h of 6.1, 6.6, 6.12, 6.18, and 7.0 to 7.4; "between" names the two compared releases around the change, not the exact release. 7.3 is a transition for iomap: struct iomap_ops has iomap_next next to the old pair. None of these changes keeps a compatibility layer. Documentation/filesystems/porting.rst lists them, with "mandatory" for those that break the build, or worse, compile and behave differently. Three strategies exist for a product: follow one LTS and port once per upgrade; keep small #if blocks on LINUX_VERSION_CODE in one compatibility header; or go upstream, where the person who changes an interface also changes your code. tinyfs targets 7.4 only, on purpose.
:::

## Upstream wants maintainers more than it wants filesystems

What `Documentation/filesystems/adding-new-filesystems.rst` asks in 7.4:

- **Need**: why an existing filesystem, or FUSE, is not enough
- **Interfaces**: folios and iomap; buffer heads for data have to be justified
- **Tools**: `mkfs` expected, `fsck` strongly recommended
- **Tests**: a documented way, preferably fstests, with results
- **People**: a `MAINTAINERS` entry, two or more maintainers preferred, known users
- **Afterwards**: follow the VFS changes, fix fuzzer reports, or be removed

tinyfs would be refused, and rightly: no users, buffer heads, no repair tool.

::: notes
The document is worth reading in full before a project starts, because it states what unmaintained filesystems cost everyone: each change of the VFS has to be applied to code that nobody can test. It names FUSE as the better place for a small user base. A period of maintenance outside the tree is presented as a way to build a record. For an embedded product, the honest list is short. Use an existing filesystem if one fits, EROFS, F2FS, ext4, or UBIFS. If the difference is in the content, such as a device view or an archive, use FUSE. If the difference is in the storage, look at device mapper or ublk. A private kernel filesystem is the last choice, and it needs a named person for the life of the product.
:::

## Lab 18: complete the kernel port of tinyfs

`labs/lab18/start/` builds and mounts, but five functions are incomplete. Run the test after each one.

| Task | File | Function | Test |
|---|---|---|---|
| 1 | `map.c` | `tinyfs_get_block()` | files can be written |
| 2 | `file.c` | `tinyfs_setsize()` | truncate, no old data |
| 3 | `inode.c` | `tinyfs_evict_inode()` | space comes back |
| 4 | `file.c` | `tinyfs_fsync()` | data survives a power cut |
| 5 | `map.c` | lock order | lockdep stays silent |

```sh
docker/lab/run.sh 'sh labs/lab18/check.sh labs/lab18/start'
```

::: notes
Plan 60 minutes. The result to reach: the same image works with both versions. Participants work on their own copy and test it in the VM; an oops costs a reboot of 10 seconds. Encourage reading the report before changing the code: KASAN names the object and the place where it was freed, and lockdep names both orders. The most frequent mistake in task 1 is to forget the second lookup after down_write(); the test with four parallel writers rarely finds it, so discuss it. In task 2, it is to free the blocks before the page cache is truncated. The solution is src/07-tinyfs-kernel/step4, and labs/lab18/solution/README.md explains each answer. Without KVM, the VM is much slower: use the fast tests only.
:::

## Key takeaways

- The disk format is the contract; the implementation can change sides
- FUSE requests and VFS methods match one to one. The new work is the page cache: dirty data, truncation, and errors that arrive later
- `get_block()` and generic code give read, write, and `mmap()`; the end of the file stays your problem
- Validate every field from the disk, with sums that cannot overflow
- Write the lock order down; let lockdep verify it before users do
- Equivalence needs three witnesses: a reference filesystem, the other implementation, and an independent checker
- Port for a measured reason, and count the maintenance

::: notes
Two sentences to leave with participants. A FUSE prototype is not wasted work: format, tools, checker, and tests all survived the port, and they are more than half of the project. And the kernel code of tinyfs is about 2,000 lines with comments, of which very few move data; the rest is about names, sizes, errors, and order. For further reading, take fs/minix for the same design, fs/ext2 for groups and direct I/O through iomap, and fs/exfat or fs/erofs for filesystems that are written for current interfaces. Module 19 goes on with fault injection, fuzzing, and planted bugs in a module that looks like this one.
:::

## Quiz

1. `FORGET` has no equivalent request in a kernel filesystem. Which method does its work, and what must it do first?
2. Why does `tinyfs_get_block()` look the block up again after `down_write()`?
3. An image has an extent with `e_physical = 0xffffffff` and `e_len = 3`. Which mistake would accept it?
4. lockdep reports a circular dependency, but the test passed. Is there a bug?
5. A file is written and `fsync()` returns 0. After a power cut, the file does not exist. Whose fault is it?

::: notes
1. evict_inode(). It empties the page cache with truncate_inode_pages_final() before it frees blocks; otherwise a dirty folio could be written into a block that already belongs to another file.
2. No lock was held between up_read() and down_write(). Another writer, or a page fault, can have filled the hole. Without the second lookup, one logical block gets two extents.
3. A sum in 32 bits: 0xffffffff + 3 is 2, which is below the number of blocks. tinyfs_check_inode() computes in 64 bits.
4. Treat it as one. lockdep proves that two orders exist; a deadlock needs both at the same moment, which tests rarely produce. An outer lock can make the two exclude each other, as in this module, but then the code is correct by accident, and lockdep has stopped checking after its first report.
5. The application's. fsync() on a file covers the file, not the name in the directory. It must call fsync() on the directory too. The FUSE version hides this mistake, because it syncs the whole image.
:::
