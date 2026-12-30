---
module: 01
title: Introduction to the storage stack
part: I
minutes: 60
slides: 14
labs: lab01
kernel: 7.4
---

## Goal: place every storage component on one map

After this module you can:

- name the layers between `read()` and the device, and the job of each one
- say which layers a given filesystem or I/O mode skips
- find the source file that implements a layer
- trace one system call from its entry point to the driver

The rest of the course opens each box of this map in turn.

**A storage problem is easier to solve once you know which layer owns it.**

::: notes
Ask the group where they would look first when a write is slow, when a file is missing after a power cut, and when a mount fails. The answers usually name the filesystem each time, but the three problems belong to different layers: the page cache and the block layer for the first, durability rules and the device cache for the second, the mount API for the third. Keep the answers on a board and return to them at the end of module 4.
:::

## The VFS solves one problem: many filesystems, one interface

A program calls `open()`, `read()` and `rename()`. It does not know, or care, whether the file is on ext4, NFS, or `/proc`.

The VFS (Virtual File System) is the kernel layer that makes this work. It provides:

- **one API**: the same system calls and error codes for every filesystem
- **shared services**: path walk, permissions, locking, mount tree, notification
- **shared caches**: dentries, inodes, and file data
- **a contract**: operation tables that a filesystem fills in

**A filesystem translates between VFS objects and its own format. The VFS does the rest.**

::: notes
The name is historical: SunOS introduced the idea in the 1980s to run UFS and NFS side by side. In Linux the VFS is the code in fs/ that is not inside a filesystem directory, plus a good part of mm/ for the page cache. The size of the split matters to a filesystem author: a small read-only filesystem needs a few hundred lines because name parsing, permission checks, caching, readahead and mmap come from generic code. Module 9 shows it with emptyfs and then hellofs.
:::

## "Everything is a file" really means "everything has a descriptor"

| Object | Path in a filesystem? | `read()` / `write()`? | Mostly used through |
|---|---|---|---|
| Regular file | yes | yes | read, write, mmap |
| Device node | yes (`/dev`) | often | `ioctl()` |
| Pipe, FIFO | FIFO only | yes | read, write |
| Socket | only `AF_UNIX`, for the address | yes | send, recv, `setsockopt()` |
| epoll, eventfd, timerfd | no: anonymous inode | some | own system calls |
| Process, namespace | `/proc/PID/ns/*` | no | `setns()`, pidfd calls |
| Network interface | no | no | netlink |

**The common part is the descriptor: `close()`, `dup()`, `poll()`, and passing it to another process.**

::: notes
Anonymous inodes come from fs/anon_inodes.c. They give a struct file to an object that has no name, which is why /proc/PID/fd shows links such as anon_inode:[eventpoll]. Sockets live in sockfs, a pseudo filesystem that user space cannot mount. ioctl() is the escape hatch: it carries what read and write cannot express, at the price of an interface that no generic tool understands. Network interfaces are the classic counter-example: they have no file and no descriptor at all.
:::

## The storage stack, from system call to device

![D01-1. The Linux storage stack. Blue: generic code. Green: filesystem code. Violet: page cache.](../diagrams/svg/D01-1-storage-stack.svg)

::: notes
Read it from top to bottom. The left column is the usual case: an ext4 or XFS file on an SSD. Direct I/O, in red, leaves the filesystem layer without the page cache. The columns on the right have no block layer: raw flash goes to MTD, network filesystems go to a socket, FUSE goes back up to a user process, and pseudo filesystems stop in memory. The page cache is drawn inside the filesystem band because the filesystem decides, per file, whether to use it. FUSE and tmpfs do use it, although their columns are drawn apart. JFFS2 uses MTD directly, without UBI.
:::

## Each layer has one job and one unit of work

| Layer | Works with | Main job |
|---|---|---|
| VFS | path, `struct file`, byte range | names, permissions, open files |
| Page cache | folio | keep file data in memory, delay writes |
| Filesystem | file block, extent | map a file offset to a place on the device |
| Block layer | `bio`, then `request` | merge, schedule, dispatch to hardware queues |
| Driver | hardware command | talk to one kind of controller |
| Device | sector, flash page | store the data, often in its own cache first |

**A bug or a delay is easier to locate when you know the unit: a wrong byte range is not a block layer problem.**

::: notes
A folio is a physically contiguous, power-of-two set of pages that the kernel handles as one object. An extent is a run of consecutive blocks. A bio describes one I/O to a contiguous range of sectors with a list of memory segments; blk-mq turns one or more bios into a request. Each translation can be watched: filemap and readahead events for folios, ext4 or iomap events for blocks, block events for bios and requests. The device adds a last translation, the flash translation layer, that Linux cannot see on eMMC, UFS and SSD.
:::

## Many paths skip layers

![D01-2. Layers used by eight kinds of access. Dashed: the path goes around this layer.](../diagrams/svg/D01-2-paths-skip-layers.svg)

::: notes
Direct I/O bypasses the page cache but must stay coherent with it, so it still flushes and invalidates cached folios of the range. DAX maps persistent memory straight into the process: after the fault there is no kernel code on the path. Network filesystems use the page cache, which is why they need a cache coherence protocol. For tmpfs the page cache is not a cache but the only copy, so its folios can go to swap but cannot be dropped. A raw block device also has an inode and a page cache of its own, distinct from the page cache of the files stored on it.
:::

## The object model: C structures, operation tables, `container_of()`

```c
/* include/linux/fs.h, shortened: behavior */
struct file_operations {
	ssize_t (*read_iter) (struct kiocb *, struct iov_iter *);
	int (*fsync) (struct file *, loff_t, loff_t, int datasync); /* ... */
};
/* fs/ext4/ext4.h, shortened: private data around the VFS object */
struct ext4_inode_info {
	/* ... */ struct inode vfs_inode; /* ... */
};
static inline struct ext4_inode_info *EXT4_I(struct inode *inode)
{
	return container_of(inode, struct ext4_inode_info, vfs_inode);
}
```

- Call: `file->f_op->read_iter(kiocb, iter)`. A NULL member means "not supported" or "generic behavior"
- One allocation holds both parts. Superblock and file use a pointer instead: `s_fs_info`, `private_data`

::: notes
What NULL means depends on the member. A NULL read_iter and read makes vfs_read() return -EINVAL; a NULL permission in inode_operations selects generic_permission(); a NULL d_op is the normal case. When you read a filesystem, start with its tables: they are its table of contents. Tables are const, so an attacker with a write primitive cannot redirect them. container_of() subtracts the offset of the member from its address. The filesystem must therefore own the allocation: alloc_inode() takes an object from its slab cache, and free_inode() returns it after an RCU grace period, because a lockless path walk can still look at the inode.
:::

## Source map: where each layer lives in Linux 7.4

| Path | Content |
|---|---|
| `fs/namei.c`, `fs/dcache.c` | path walk, dentry cache |
| `fs/open.c`, `fs/read_write.c`, `fs/file_table.c` | open, read, write, life of `struct file` |
| `fs/inode.c`, `fs/super.c`, `fs/namespace.c` | inodes, superblocks, mounts |
| `mm/filemap.c`, `mm/readahead.c` | page cache, readahead |
| `fs/fs-writeback.c`, `mm/page-writeback.c` | flusher, dirty limits |
| `fs/iomap/`, `fs/buffer.c` | mapping libraries: new and old |
| `block/`, `drivers/nvme/`, `drivers/block/` | block layer, drivers |
| `include/linux/fs.h`, `include/linux/fs/` | the structures and the tables |

::: older
Before the headers were split, `struct super_block` was in `include/linux/fs.h`. It is now in `include/linux/fs/super_types.h`.
:::

::: notes
The header fs.h was split to cut compile time, so a grep limited to fs.h misses the superblock. Start with Documentation/filesystems/vfs.rst for the contract, and Documentation/filesystems/porting.rst for the list of changes that every filesystem had to follow: it is the best history of the VFS interface. Documentation/filesystems/locking.rst says which locks are held for each callback. fs/namei.c is about 6,600 lines and mm/filemap.c about 4,800, so navigate by function name rather than from top to bottom.
:::

## One `read()` crosses every layer, but only on a miss

![D01-3. A 4 KiB buffered read that misses the page cache, on ext4 and virtio-blk](../diagrams/svg/D01-3-one-read.svg)

::: notes
The left side runs in the context of the calling process, down to the doorbell write that tells the device about the request. The process then sleeps on the locked folio. The right side starts with an interrupt: the block layer completes the request, ext4 marks the folios uptodate and unlocks them, and this wakes the reader, which copies the data. On a hit, everything below filemap_get_pages() disappears. That is the difference between under a microsecond and tens of microseconds or more. Modules 4 and 7 follow each half in detail.
:::

## The same path, seen by the function graph tracer

```text
vfs_read() {
  rw_verify_area() { security_file_permission() { /* ... */ } }
  ext4_file_read_iter() {
    generic_file_read_iter() { filemap_read() { filemap_get_pages() {
      filemap_get_read_batch() { /* ... */ }                     nothing found
      page_cache_sync_ra() { page_cache_ra_order() { do_page_cache_ra() {
        page_cache_ra_unbounded() {
          filemap_add_folio() { /* ... */ }                      four times
          read_pages() {
            ext4_readahead() { ext4_mpage_readpages() {
              ext4_map_blocks() { /* ... */ }
              submit_bio() { /* ... */ blk_mq_submit_bio() { /* ... */ } } } }
            blk_finish_plug() { /* ... */ virtio_queue_rqs() { /* ... */ } } } } } } }
      io_schedule() { /* ... */ }                                sleeps here
```

**A cold 4 KiB read calls several hundred functions, a warm one about thirty. Both start and end the same way.**

::: notes
Condensed from a real trace of the perf kernel in the lab VM, made with src/11-tracing/read-graph.sh: 517 lines for the cold read, 41 for the warm one. Nesting is folded and the comments on the right are added. The request is for one page but filemap_add_folio() runs four times: this is readahead. The bio is not sent by submit_bio(): it waits in the plug of the task, and blk_finish_plug() hands it to virtio_queue_rqs(). The sleep in io_schedule() took 1.25 ms of the 1.55 ms total, on a busy host. filemap_update_page() is missing because the compiler inlined it. On the debug kernel the same read gives more than 17,000 calls, mostly stack traces recorded by KASAN.
:::

## Test environment: break a kernel that is not yours

| Need | Tool |
|---|---|
| A real kernel, real drivers | QEMU VM: `docker/lab/run.sh 'command'` |
| Find memory and locking bugs | debug kernel: KASAN, lockdep |
| Measure | perf kernel: `VM_KERNEL=perf` |
| A quick test of generic VFS code | UML (User Mode Linux), or KUnit |
| See the calls | ftrace, trace-cmd |
| Aggregate events | bpftrace |
| Read kernel state | debugfs, `/proc`, `drgn` |

::: embedded
On a target, ftrace is often the only tool: it needs no compiler and no libraries, only `CONFIG_FTRACE` and `/sys/kernel/tracing`.
:::

::: notes
The lab VM has three empty 2 GiB disks: vda on virtio-blk, nvme0n1 on an emulated NVMe controller, and sda on an emulated SCSI controller that claims to rotate. The debug kernel is several times slower than the perf kernel, so never quote a latency measured on it. Even on the perf kernel, the numbers in this course come from a VM on a shared host: use them to compare two cases, not as the speed of a device. The scripts in src/11-tracing work on both kernels. UML and drgn are not part of the lab image.
:::

## Lab 01: trace one `read()`

**Objective:** produce an annotated call graph of one `read()`, from the system call to the driver.

1. Prepare an ext4 filesystem: `sh labs/lab01/start/prepare.sh`
2. Trace a cold read: `sh src/11-tracing/read-graph.sh -c /mnt/lab01/data`
3. Trace the same read again without `-c`
4. Fill in `layers.tsv`: which layer owns each function?
5. Run `annotate.py` on the cold trace

**Expected result:** the cold read enters the layers in the order VFS, filesystem, page cache, block, driver. The warm read stops at the page cache.

::: notes
Allow 30 minutes. The trace is long, several hundred lines on the cold read, and that is the point: students must learn to skip the locking and memory allocation helpers and to follow the operation tables. If someone is lost, limit the depth with -d 6 and increase it step by step. The filesystem appears twice, before and after the page cache, because generic code calls back into it through a_ops->readahead(). Ask why this matters: it is the pattern of the whole VFS.
:::

## Key takeaways

- The VFS gives one interface and shared caches to all filesystems
- Objects are C structures; behavior comes from operation tables
- A path through the stack can skip the cache, the block layer, or the device
- On a cache hit, the filesystem format, the block layer, and the device are not involved

::: notes
Return to the three problems from the first slide: the slow write, the file missing after a power cut, the mount that fails. The group can now name a layer for each one. If one idea must remain, it is the pattern of the stack: generic code does the checks and the caching, calls the filesystem through a table, and the filesystem calls generic code back with the help of a library such as iomap. The next module gives names and lifetimes to the objects that travel along this path.
:::

## Quiz

1. Which layer turns a file offset into a sector number?
2. Which layers does an `O_DIRECT` read on ext4 skip?
3. Why does `struct inode` sit inside `struct ext4_inode_info`?
4. Does a socket have an inode? Does it have a path?
5. A second read of the same file is 100 times faster. Which layers were not used?

::: notes
Answers. 1: the filesystem, through its extent tree or block map, often with the help of iomap. 2: only the page cache; the block layer and the driver are still used. 3: so that one allocation holds both, and container_of() gets from the generic object to the private one without a pointer. 4: it has an inode, in sockfs, but no path that open() accepts; an AF_UNIX address in a filesystem is a separate inode used only to find the socket. 5: the filesystem mapping, the block layer, the driver and the device; the data came from the page cache.
:::
