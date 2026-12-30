---
module: 04
title: File I/O, page cache, and durability
part: I
minutes: 135
slides: 28
labs: lab04
kernel: 7.4
---

## Goal: follow every byte between a program and the device

After this module you can:

- trace a buffered read and a buffered write through the page cache
- explain readahead, dirty limits, and writeback, and tune them
- choose between buffered I/O, direct I/O, `mmap()`, and io_uring
- write data that survives a power cut, and prove that the flush was sent
- say what `fsync()` reports after a write error, and to whom

**Two questions run through the module: where is the data now, and who waits for it?**

::: notes
This is the longest module, so plan a break after the direct I/O slides. Three parts: the read path with readahead; the write path with writeback and throttling; then the contracts with user space: direct I/O, mmap, durability, errors, and asynchronous I/O. The path below submit_bio() is module 7, the journal is in module 13. Keep D01-1 visible: almost everything here happens in the violet box and at its two borders, with the filesystem above and the mapping library below.
:::

## `vfs_read()` checks, wraps, and delegates

```c
/* fs/read_write.c, new_sync_read() */
	struct kiocb kiocb;
	struct iov_iter iter;
	ssize_t ret;

	init_sync_kiocb(&kiocb, filp);
	kiocb.ki_pos = (ppos ? *ppos : 0);
	iov_iter_ubuf(&iter, ITER_DEST, buf, len);

	ret = filp->f_op->read_iter(&kiocb, &iter);
```

- Before it: open mode, user address range, LSM and fanotify permission; at most `INT_MAX & PAGE_MASK` bytes, just under 2 GiB
- **`kiocb`**: which file, which offset, which rules (`ki_flags`), and whom to call at completion
- **`iov_iter`**: where the data goes: one buffer, a vector, kernel memory, folios

**`read()`, `preadv2()`, io_uring, splice, and AIO differ only in how they fill these two structures.**

::: notes
ki_flags starts from the open flags (O_DIRECT gives IOCB_DIRECT, O_DSYNC gives IOCB_DSYNC) and preadv2()/pwritev2() add per-call RWF_ flags such as RWF_NOWAIT, RWF_DSYNC, RWF_ATOMIC and RWF_DONTCACHE. If ki_complete is NULL, the call is synchronous. vfs_write() is the mirror image, with file_start_write() around the call: it holds off a filesystem freeze. A read may return fewer bytes than asked: at end of file, after a signal, or because of the 2 GiB limit. Programs must loop.
:::

## A buffered read: hit or miss

![D04-1. Buffered read on a page cache hit and on a miss](../diagrams/mermaid/D04-1-buffered-read.mmd)

::: notes
filemap_get_pages() collects a batch of folios under RCU, each with folio_try_get(). A folio that is present but not uptodate means that somebody else is reading it: wait for its lock, then use it. On a hit there is no lock at all on ext4; XFS takes its inode lock shared so that a read never sees half of a concurrent write. The copy happens without the folio lock, and i_size is read after the uptodate check, so a racing truncate gives a short read, not garbage. invalidate_lock is held shared while new folios are filled, which keeps hole punching away.
:::

## States of a folio in the page cache

![D04-4. States of a page cache folio](../diagrams/svg/D04-4-folio-states.svg)

::: notes
Two flags answer two questions: uptodate, "may a reader copy from it?", and dirty, "does the device need it?". A folio can be dirty and under writeback at the same time if it is written again during the I/O. Devices or filesystems that need stable content, for checksums or parity, set a flag, and folio_wait_stable() then makes the writer wait. Reclaim takes only clean folios, and leaves writing to the flusher. The transition to writeback goes through folio_clear_dirty_for_io(), which also write-protects the folio in every process that maps it, so that the next store is noticed.
:::

## Readahead: the window grows while the reader stays sequential

![D04-6. Growth of the readahead window for a sequential reader](../diagrams/svg/D04-6-readahead-window.svg)

::: notes
A miss calls page_cache_sync_ra(). A hit on a folio with the readahead flag calls page_cache_async_ra(), which submits the next window before the reader needs it: with a fast enough device the reader never waits again. The picture gives the numbers for 4 KiB reads. With larger reads the first window is larger, because get_init_ra_size() starts from the request size. On mappings that support large folios, the order of the new folios also grows, by two at each async round. A read of the first page of a file is always assumed to be sequential.
:::

## Readahead, observed and controlled

```text
why       index   size    async    max      dd bs=4k, read_ahead_kb = 128
sync          0      4        3     32
async         4      8        8     32
async        12     16       16     32
async        28     32       32     32
async        60     32       32     32
```

| Control | Effect |
|---|---|
| `/sys/block/DEV/queue/read_ahead_kb` | maximum window: 128, or more if the device asks |
| `posix_fadvise(SEQUENTIAL)` | doubles the maximum for this open file |
| `posix_fadvise(RANDOM)` | reads only what is asked |
| `posix_fadvise(WILLNEED)`, `readahead()` | start reading a range now |

::: notes
Output of src/11-tracing/readahead.bt in the lab VM, in pages; it matches the previous figure. The default is no longer always 128: blk_apply_bdi_limits() uses twice the optimal I/O size, and for rotational disks without that value, twice the maximum I/O size. In the VM, nvme0n1 has 128 KiB but vda and sda have 8192, so the run first set 128. The maximum also depends on the filesystem: Btrfs and network filesystems set their own value in the bdi (backing device info). On eMMC, increasing it from 128 to 512 KiB is a common gain for boot time. Measure with your own access pattern: boot is a mix of sequential reads and page faults.
:::

## A buffered write only changes memory

![D04-2. Buffered write, then writeback later](../diagrams/mermaid/D04-2-buffered-write.mmd)

::: notes
When write() returns, the data is in the page cache and visible to every other reader, but a power cut loses it. The writer holds i_rwsem exclusive, so two writes to one file never mix, and an O_APPEND write is atomic. With delayed allocation on ext4, write_begin only reserves space; the blocks are chosen in writepages(), when the size of the data is known. ENOSPC must be reported by write(), and this is why the reservation exists. Overwriting part of a block that is not cached costs a read first. A write of whole blocks does not.
:::

## Two write loops: `write_begin` and iomap

| | `generic_perform_write()` | `iomap_file_buffered_write()` |
|---|---|---|
| Used by | ext4 (default), FAT, F2FS, many others | XFS, GFS2, exFAT, NTFS, FUSE writeback, ext4 with `buffered_iomap` |
| Asks the filesystem | for each folio | once for each extent |
| State of a block in a folio | `buffer_head` | a bitmap in `iomap_folio_state` |
| Calls | `->write_begin()`, `->write_end()` | `iomap_iter()`, then `iomap_write_iter()` |

The copy from user memory is atomic: page faults are disabled, because the folio is locked.

```c
/* mm/filemap.c, generic_perform_write() */
		copied = copy_folio_from_iter_atomic(folio, offset, bytes, i);
```

If the source page is not in memory, the copy is short; the loop faults it in and tries again.

::: notes
The atomic copy avoids a deadlock: the user can pass a buffer that is a mapping of the very same file and page. A fault would then wait for the folio lock that the writer already holds. The advantage of iomap is the inverted loop: map once, then work on many folios, which fits large folios and large extents. In 7.4, write_begin and write_end receive the kiocb instead of the file, and iomap iterators use a single callback, iomap_iter_next_fn. Module 5 lists the callbacks, module 10 compares the filesystems. The buffered_iomap option of ext4 is off unless you ask for it.
:::

## Writeback: who writes dirty data, and when

One worker per device, `flush-MAJ:MIN` in the kworker name, runs `wb_workfn()`:

| Trigger | Rule |
|---|---|
| Age | dirty for more than `vm.dirty_expire_centisecs` (30 s), checked every `vm.dirty_writeback_centisecs` (5 s) |
| Amount | dirty data above the background threshold |
| Request | `sync()`, `syncfs()`, `fsync()`, `sync_file_range()` |
| Memory pressure | reclaim meets many dirty folios |

Inodes move between lists of `struct bdi_writeback`: `b_dirty` → `b_io` → done, or `b_more_io` when a time slice ends.

**Without `fsync()`, expect to lose about 35 seconds of data, plus the time until the journal commit.**

::: notes
Measured in the VM: a 64 KiB write reached the device 34.5 s later, and jbd2 committed the new file size 6 s after that. The age is that of the inode: dirtied_when is set when it becomes dirty for the first time, not at each write, so a file that is written all the time is still written out. writeback_sb_inodes() gives each inode a share of pages, which keeps one huge file from starving small ones. Cgroup writeback creates one bdi_writeback per memory cgroup and device, so a container is throttled by its own dirty pages. fsync() does not go through the worker: it calls writepages() in the context of the caller.
:::

## Dirty limits: first the flusher starts, then the writer waits

| Setting | Default | Meaning |
|---|---|---|
| `vm.dirty_background_ratio` | 10 | flusher starts, in % of available memory |
| `vm.dirty_ratio` | 20 | hard limit for writers |
| `vm.dirty_background_bytes`, `vm.dirty_bytes` | 0 | same, in bytes; replace the ratios |

- `balance_dirty_pages()` begins to slow writers at the **middle** of the two thresholds
- It makes them sleep in small steps, at most 200 ms, so that they write at the speed of the device
- "Available" means free memory plus page cache, not total memory

::: embedded
On a board with slow eMMC and 2 GiB of RAM, 20% is hundreds of MiB: many seconds of `sync` at shutdown. Set `dirty_bytes` to about one second of device bandwidth.
:::

::: notes
The controller estimates the write bandwidth of the device and gives each task a dirty rate, so that dirty memory settles between the freerun ceiling and the limit. This replaced the older design where the writer itself did the writeback in process context. A task with real-time priority gets a slightly higher limit. If the background threshold is set at or above the limit, the kernel uses half of the limit. A write with RWF_NOWAIT, or from io_uring, does not sleep here: it returns EAGAIN and is retried in a worker. The tracepoint writeback:balance_dirty_pages shows each pause with its reason.
:::

## Dirty memory during a large write

`dirty_background_bytes` = 32 MiB, `dirty_bytes` = 96 MiB, `dd` writes 768 MiB to ext4:

```text
   s  dirty  wback  MiB; D dirty, w under writeback
 0.4     20     48  DDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 0.6     29     48  DDDDDDDDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 0.8     20     48  DDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 1.0     26     48  DDDDDDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 1.2     31     48  DDDDDDDDDDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 1.4     21     64  DDDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 1.6      9     80  DDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 1.8     26     64  DDDDDDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 2.0     29     48  DDDDDDDDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 2.2     18     64  DDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 2.4     23     64  DDDDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
 2.6     26     48  DDDDDDDDDDDDDDDDwwwwwwwwwwwwwwwwwwwwwwwwwwwwww
```

**The sum never passes the limit: the peak was 95 MiB. From then on, `dd` runs at the speed of the disk.**

::: notes
Real samples of /proc/meminfo from lab 04 in the lab VM, one line per 0.2 s. "Dirty" is waiting for the flusher, "wback" is submitted and not yet complete. Most of the memory is under writeback: the flusher starts at 32 MiB and submits faster than the disk writes. The amounts are meaningful, the times are not: the host was busy with other work. With the default ratios, this VM would accept several hundred MiB before it slows the writer. That looks fast in a short benchmark, and the bill comes at the next fsync() or at shutdown.
:::

## Who can work on one file at the same time?

| Operation | ext4 | XFS |
|---|---|---|
| Buffered read | no inode lock | `i_rwsem` shared |
| Buffered write | `i_rwsem` exclusive | `i_rwsem` exclusive |
| Direct read | shared | shared |
| Direct write, aligned, inside the file | shared | shared |
| Direct write that extends the file | exclusive | exclusive |
| Truncate, hole punch | exclusive, plus `invalidate_lock` | the same |

- ext4: a read during a write can see **half** of the new data. XFS: never
- Two buffered writers to one file never run in parallel, even on separate ranges
- Page faults take `invalidate_lock` or folio locks, never `i_rwsem`

::: notes
POSIX asks for atomic reads and writes on regular files, and most Linux filesystems do not give it for reads. Programs that depend on it work on XFS and fail, rarely, on ext4. The write lock is the reason why parallel buffered writers do not scale on one file; several files, or direct I/O, do. A page fault cannot take i_rwsem because the write path can fault on its own user buffer while it holds it. Truncate therefore needs invalidate_lock to stop faults, and i_dio_count, through inode_dio_wait(), to wait for direct I/O that no longer holds the lock.
:::

## `preadv2()` and `pwritev2()`: rules for a single call

| Flag | Effect |
|---|---|
| `RWF_NOWAIT` | return `EAGAIN` instead of waiting for a device or a lock |
| `RWF_DSYNC`, `RWF_SYNC` | this write is durable when the call returns |
| `RWF_APPEND`, `RWF_NOAPPEND` | ignore the offset; or ignore `O_APPEND` |
| `RWF_DONTCACHE` | go through the page cache, then drop the folios |
| `RWF_ATOMIC` | all or nothing after a power cut; direct I/O, limited sizes |
| `RWF_HIPRI` | poll for the completion of a direct I/O |

A cheap latency trick: try `RWF_NOWAIT` in the main thread, and send only the misses to a worker thread.

::: notes
The flags map to IOCB_ flags in kiocb_set_rw_flags(). An unsupported flag gives EOPNOTSUPP, so a program can probe and fall back. RWF_ATOMIC is for databases: it removes the double write that protects 16 KiB pages against torn writes. Its limits come from the device and the filesystem; ask statx() with STATX_WRITE_ATOMIC for the minimum and maximum sizes. It says nothing about when the data is durable: add RWF_DSYNC for that. RWF_DONTCACHE writes start writeback at once, and the folios are dropped when it completes.
:::

## Direct I/O: from user memory to the device

`O_DIRECT` removes the copy and the cache. The device reads or writes the user pages directly.

- `iomap_dio_rw()` pins the user pages, maps the range, submits bios, and waits, or returns `-EIOCBQUEUED` when asynchronous
- File offset and length must be aligned to `stx_dio_offset_align`, memory to `stx_dio_mem_align`: ask with `statx(STATX_DIOALIGN)`
- A wrong alignment gives `EINVAL`; so does `open()` when there is no support

```text
/mnt/c/data    mem 512 offset 512       ext4 on virtio-blk
/dev/nvme0n1   mem   4 offset 512       NVMe block device
O_DIRECT pread off 100 len 512 [Errno 22] Invalid argument
```

**Direct does not mean durable: the data can still be in the cache of the device. You need `O_DSYNC` or `fdatasync()`.**

::: notes
The output is from the lab VM, with comments added. A direct read has no readahead: one 4 KiB request at a time gives the latency of the device, so direct I/O needs large requests or many in flight. ext4 takes i_rwsem shared for an aligned overwrite inside i_size, so several writers can work in one file; a write that extends the file or needs a new block to be zeroed takes it exclusively. With O_DSYNC on a device that supports FUA, iomap sends the data with FUA and avoids a full cache flush. For XFS, STATX_DIO_READ_ALIGN can report a smaller alignment for reads than for writes.
:::

## Direct I/O and the page cache share one file

The kernel keeps them coherent, but it costs:

| Step | Direct read | Direct write |
|---|---|---|
| Before | write dirty folios of the range, wait | the same, then drop the folios of the range |
| During | `i_dio_count` keeps truncate away | the same |
| After | nothing | drop again what a reader brought back |

- If a folio cannot be dropped, `iomap_dio_rw()` returns `-ENOTBLK` and the filesystem **falls back to buffered I/O**
- The fallback is silent: the only symptom is speed

::: warning
Do not mix direct I/O with `mmap()` of the same range. The kernel does not serialize page faults against direct writes, so a mapping can keep old data.
:::

::: notes
The functions are kiocb_write_and_wait() for reads and kiocb_invalidate_pages() before writes, then kiocb_invalidate_post_direct_write(). After a fallback, ext4 writes the buffered range and drops it from the cache, to stay close to what the program asked for. Other causes of fallback are filesystem features: with data journaling or with inline data, ext4 does not do direct I/O. To detect it, watch for dirty folios during a run that should have none, or count calls to the direct path. A backup tool that reads through the cache while a database uses O_DIRECT is safe but slows the database.
:::

## `mmap()`: the page cache in your address space

| Access | Handler | Result |
|---|---|---|
| Read, folio cached | `do_read_fault()` → `->map_pages()` | minor fault; maps up to 16 pages around |
| Read, not cached | `filemap_fault()` | major fault: readahead, then wait |
| Write, `MAP_SHARED` | `do_shared_fault()` → `->page_mkwrite()` | folio dirty, then writable |
| Write, `MAP_PRIVATE` | `do_cow_fault()` | private copy, never written to the file |
| Beyond end of file | `filemap_fault()` | `SIGBUS` |

- After writeback the mapping is read-only again: the next store faults and marks the folio dirty
- `page_mkwrite()` is where the filesystem reserves space, so `ENOSPC` becomes a `SIGBUS`
- `msync(MS_SYNC)` is `fsync()` of a range. `MS_ASYNC` does nothing

::: notes
There is no error code and no short read with mmap: an I/O error or a truncate by another process is a signal, which few programs handle. File size does not change through a mapping, and the bytes after the end of file in the last page are zero and never written. For a sequential scan, read() with a buffer of 64 KiB or more is often as fast, because each fault has a cost. mmap wins for random access to data already cached, and for sharing: program code and shared libraries exist once in memory. madvise() takes the place of posix_fadvise() here.
:::

## Durability: what each call promises

| Call | Data | Metadata | Device cache flush |
|---|---|---|---|
| `write()`, `close()` | no | no | no |
| `sync_file_range()` | starts or waits for writes | **no** | **no** |
| `fdatasync()` | yes | only what is needed to read the data (size) | yes |
| `fsync()` | yes | yes | yes |
| `O_DSYNC` / `O_SYNC` | as `fdatasync()` / `fsync()` | after each write | yes |
| `syncfs()`, `sync()` | whole filesystem / all | yes | yes |

After create or rename, `fsync()` the **directory** too: `fsync()` on a file does not promise its name.

**`sync_file_range()` controls the pace of writeback. It is never a durability call.**

::: notes
sync() cannot report an error; syncfs() can. About the directory: ext4 and others often commit the new directory entry together with the file, because both are in the same transaction, but portable code must not depend on it. fdatasync() skips a commit when only timestamps changed: on an overwrite workload, this removes the journal write completely, and only the flush remains. For ext4 the choice is made from two transaction IDs in the inode, i_sync_tid and i_datasync_tid. A database that preallocates its log and overwrites it benefits the most.
:::

## `fsync()` on ext4, down to the device flush

![D04-3. fsync() on ext4 with a journal](../diagrams/mermaid/D04-3-fsync.mmd)

::: notes
Three waits: for the data, for the journal blocks, for the commit block. The commit block is sent with REQ_PREFLUSH and REQ_FUA: first flush the device cache, so that data and journal blocks are safe, then write the commit block itself to the media. If the device has no FUA, the block layer adds a second flush after it. If it has no volatile cache, both flags disappear. When the transaction needs no commit, ext4_sync_file() sends an empty flush instead, with blkdev_issue_flush(). Several fsync() calls at the same time share one commit. With the fast_commit feature, a small log record can replace the full commit.
:::

## The same `fsync()`, seen in the VM

```text
python3    writeback_dirty_folio   ino=16387 index=0 ... 15       16 folios
python3    block_rq_issue     WS   65536 bytes at 266240          data
<idle>     block_rq_complete  WS
jbd2/vda-8 jbd2_start_commit       transaction 5
jbd2/vda-8 block_rq_issue     WSM  28672 bytes at 2097336         7 journal blocks
<idle>     block_rq_complete  WSM
jbd2/vda-8 block_bio_queue    FWFSM  one block at 2097392         commit block
kworker    block_rq_issue     FF   0 bytes                        flush before
kworker    block_rq_issue     WSM  4096 bytes at 2097392          commit block
kworker    block_rq_issue     FF   0 bytes                        flush after
jbd2/vda-8 jbd2_end_commit         transaction 5
```

One bio asked for PREFLUSH and FUA. This disk has no FUA, so the block layer made **two** flushes.

::: notes
Condensed from the output of src/11-tracing/writeback-events.sh in the lab VM: a 64 KiB write to a new file, then fsync(). Some completions are left out and the comments are added. The letters are W write, S synchronous, M metadata, F flush before the data, and F after W for FUA; an empty flush is FF. The flush requests come from a kworker, because blk-flush.c runs them when the previous step completes. The same test with "write through" in queue/write_cache gives only the data, the journal blocks and the commit block: no flush at all. There are 16 folios because the lab kernel is built without transparent huge pages, which large folios need.
:::

## Replace a file so that a power cut never loses it

<!-- include: labs/lab04/solution/durable.c:24-41 lang=c -->

**Write a temporary file, `fsync()` it, `rename()`, `fsync()` the directory.**

::: notes
Each step has a reason. Without the first fsync(), the rename can reach the disk before the data and leave an empty file: a well-known bug of the early ext4 years. ext4 now detects this pattern and starts writing the data at the rename (option auto_da_alloc), but that is a mitigation, not a guarantee. Without the second fsync(), the new name can be missing after a crash; the old version is still complete, so skip it only if the old version is acceptable. The temporary file must be in the same filesystem, and preferably in the same directory. Copy the mode and the owner if they matter.
:::

## A write error is reported once per open file

`errseq_t` holds an error code, a counter, and a "seen" flag. The mapping has one (`wb_err`); each `struct file` has a sample (`f_wb_err`).

- Writeback fails: `mapping_set_error()` records it in the mapping
- `fsync()` compares the sample with the current value, returns the error, and updates the sample
- **Every** file that was open at the time gets the error, **once**
- After the error, the folio is marked clean on most filesystems: a second `fsync()` returns 0 although the data was lost

**After a failed `fsync()`, do not retry it. Write the data again, from your own copy, or stop.**

::: notes
This design dates from Linux 4.13. Before it, one flag in the mapping was cleared by the first reader, so a second process could miss the error. A file opened after the error, but before anyone has seen it, still gets it once: errseq_sample() returns 0 for an unseen error. PostgreSQL changed its error handling in 2018 for this reason and now stops instead of retrying. ext4 can react more strongly: with errors=remount-ro, an error on metadata makes the filesystem read-only. syncfs() uses the same mechanism with s_wb_err in the superblock. Module 16 injects such errors with device mapper.
:::

## Move data without copying it through user space

| Call | From → to | How |
|---|---|---|
| `sendfile()` | file → socket or file | splice through an internal pipe |
| `splice()` | pipe ↔ file or socket | moves references to folios |
| `copy_file_range()` | file → file | filesystem offload, else reflink, else splice |
| `FICLONE`, `FICLONERANGE` | file → file | **reflink**: share the blocks, copy on write |

- Reflinks: Btrfs, XFS, and others with shared extents; not ext4
- `copy_file_range()` on NFS or SMB lets the server do the copy
- Between two filesystems it works only when both are of the same type and support it; otherwise `EXDEV`

**`cp` uses `FICLONE` and `copy_file_range()` when it can: a 10 GiB copy can take milliseconds.**

::: notes
vfs_copy_file_range() tries the copy_file_range method, then remap_file_range on the same superblock, then splice. The result can be shorter than the request, so loop, and treat 0 as end of file. After a reflink, the first write to a shared block allocates a new one, which can give ENOSPC on an overwrite: a surprise for programs that preallocate. Sparse files need care, because a copy by splice fills the holes: look for them with SEEK_DATA and SEEK_HOLE. sendfile() with TLS offload or a plain socket sends page cache folios directly from memory.
:::

## io_uring: submit many, wait once

Two rings shared with the kernel: submissions (SQ) and completions (CQ). For each request:

1. Try it inline with `IOCB_NOWAIT`: a page cache hit finishes here
2. Would block? A buffered read on ext4 registers a callback on the folio lock and retries when the data arrives
3. No such support? A worker thread (`iou-wrk`) does a blocking call. Buffered **writes** on ext4 go there when they would block
4. Direct I/O: the bio completion posts the result, no thread waits

- `IORING_SETUP_IOPOLL`: poll the device instead of using interrupts; direct I/O only
- `IORING_SETUP_SQPOLL`: a kernel thread reads the SQ; no system call to submit
- Registered files and buffers avoid per-request reference counts and page pinning

::: notes
The filesystem declares what it supports in f_op->fop_flags: FOP_BUFFER_RASYNC for step 2, FOP_BUFFER_WASYNC for asynchronous buffered writes, which XFS sets and ext4 does not. FOP_DIO_PARALLEL_WRITE says that direct writes to one file can run in parallel, so io_uring does not serialize them. Completions can arrive in any order: link requests with IOSQE_IO_LINK when a write must precede its fsync. Buffers must stay valid until the completion. Many systems disable io_uring for untrusted processes with the sysctl kernel.io_uring_disabled, because of its history of security bugs.
:::

## Four ways to do file I/O, compared

![D04-5. Buffered I/O, direct I/O, mmap, and io_uring](../diagrams/svg/D04-5-io-paths-compared.svg)

::: notes
io_uring is a way to submit, not a fourth data path: it carries buffered or direct requests. Start with buffered I/O, and leave it only with a measurement in hand. Direct I/O makes sense when the program has its own cache, or when streaming data would push useful folios out of memory. For that second case, look first at RWF_DONTCACHE, uncached buffered I/O: it uses the page cache during the transfer and drops the folios at the end, with no alignment rule. Applications that write a lot and must control latency often use direct I/O with io_uring.
:::

## Locks, leases, and change notification

| Mechanism | Owner | Released |
|---|---|---|
| `flock()` | `struct file` | last `close()` of the open file |
| `fcntl(F_SETLK)`, POSIX | process | **any** `close()` of this file by the process |
| `fcntl(F_OFD_SETLK)` | `struct file` | last `close()` of the open file |
| `fcntl(F_SETLEASE)` | `struct file` | broken when another process opens the file |

- All are **advisory**: `read()` and `write()` ignore them
- **inotify** watches inodes and directories; **fanotify** watches a mount or a filesystem and can refuse an access
- Notification is best effort: the queue can overflow (`IN_Q_OVERFLOW`), then scan again

::: notes
The POSIX rule is a trap: a library that opens and closes the same file drops the locks of the program. Use OFD locks (Open File Description) in new code: byte ranges, without the trap. A lease holder gets a signal and has lease-break-time, 45 seconds by default, to finish; Samba and nfsd use leases to give caches to clients. The code is in fs/locks.c and fs/notify/. Hooks such as fsnotify_modify() sit in the VFS, so changes through mmap() give no event, and changes made by another client of a network filesystem are not seen.
:::

## Lab 04: dirty pages, writeback, and `fsync()`

**Objective:** watch dirty data leave memory, and find the device flush that `fsync()` sends.

1. `sh labs/lab04/start/dirty-run.sh /mnt/lab04/big out.csv`: a 768 MiB write with low limits
2. Draw it: `python3 labs/lab04/start/plot.py out.csv`. Find the two thresholds
3. `sh src/11-tracing/writeback-events.sh /mnt/lab04/small 64`: find the data, the journal, and the flush
4. Repeat with `-n`: how long before the flusher writes?
5. Complete `durable.c`, and check the order of its calls with `strace`

**Expected result:** dirty memory stays between the thresholds, and the trace of `fsync()` contains a request with the `F` flag.

::: notes
Allow 45 minutes. In step 2, change the limits and predict the new curve before running. In step 3, read the rwbs column: W is a write, S synchronous, M metadata, and F a flush, before the data when it is the first letter and FUA when it follows W. Step 4 takes more than 30 seconds with the default settings: the students can lower dirty_expire_centisecs. As an extension, run the fsync trace on /dev/sda and on /dev/nvme0n1 and compare the flush sequence, then write "write through" to queue/write_cache of the device and look for the difference.
:::

## Key takeaways

- A read waits only on a miss, and readahead makes misses rare for sequential readers
- `write()` changes memory. The flusher, a limit, or `fsync()` brings the data to the device
- Above the dirty limits, the writer runs at the speed of the device
- Direct I/O is about the copy and the cache, not about durability
- Durable replace: write, `fsync()`, `rename()`, `fsync()` the directory
- A write error is reported once per open file; the data may be gone

::: notes
Come back to the two questions of the first slide. For each operation of the module, ask where the data is when the call returns, and who waited. For write(): in the page cache, nobody, unless the limits were reached. For a direct write: in the device, maybe in its volatile cache, the caller waited. For fsync(): on the media, the caller waited for everything. For a store to a mapping: in the page cache, nobody, but the first store in each page paid a fault. If the group can fill this table, the module has done its job.
:::

## Quiz

1. A program writes 100 MiB and exits. The power fails 10 seconds later. What is on the disk?
2. Why is `dirty_background_ratio` lower than `dirty_ratio`?
3. An `O_DIRECT` write returned success. Is it safe against a power cut?
4. `fsync()` returned `EIO`, then 0 on the second call. Is the data on the disk?
5. A 4 KiB sequential reader on a cold file: how many times does it wait if the device is fast enough?

::: notes
Answers. 1: nobody knows: perhaps nothing, perhaps a part; exit and close() write nothing. Background writeback may have started if the amount passed the threshold. 2: so that the flusher works before any writer has to wait; the gap absorbs bursts. 3: no; the device can hold it in a volatile cache; use O_DSYNC or fdatasync(). 4: no; the error was reported once and the folios were probably marked clean. 5: once, for the first window; then async readahead stays ahead of it.
:::
