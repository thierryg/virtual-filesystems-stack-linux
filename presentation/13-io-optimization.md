---
module: 13
title: I/O optimization
part: IV
minutes: 135
slides: 30
labs: lab13
kernel: 7.4
---

## Every optimization trades something for its gain

By the end of this module, you can:

- Place each tuning point on the storage stack
- Explain its mechanism, its setting, and its cost
- Select one from an observation, not from a list of tips
- Prove the effect with a before and after measurement
- Say what durability you gave up, if any

Each topic uses the same card: **mechanism, setting, helps, hurts, measure**.

::: notes
The module goes down the stack, from the application to the device. The largest gains are usually at the top: an I/O that you do not issue is free, while a scheduler tunable changes a few percent on most devices. The settings and defaults come from the 7.4 source and documentation. No slide promises a gain: that depends on the workload and the device, and Module 15 explains how to measure it.
:::

## Change one thing at a time, against a workload model

1. **Model**: read or write, size, random or sequential, depth, sync policy, working set against RAM
2. **Metric**: one number that the user feels, such as the p99 of a read, or boot time
3. **Baseline**: several runs, with their spread
4. **Hypothesis**: "the time is in X, so Y will reduce it"
5. **One change**, then the same runs
6. **Keep or revert**: revert when the gain is smaller than the spread

::: warning
If a change makes `fsync()` faster, first ask what the call no longer guarantees.
:::

::: notes
Step 6 is the one that teams skip. A system then collects settings that nobody can justify, and that hurt after the next hardware change. Write the measurement next to the setting: in the udev rule, in the sysctl.d file, or in the device tree commit message. A gain in a synthetic test that does not move the metric of step 2 is not a gain for the product.
:::

## Tuning points exist at every layer

![D13-1. Tuning points, from the application to the device](../diagrams/svg/D13-1-tuning-points.svg)

::: notes
The right column groups the layers by the kind of gain. The top removes work of the CPU: system calls, copies. The middle removes I/O: a cache hit, a merged journal commit, a larger extent. The bottom removes waiting: order, limits, queue length. The bottom cannot make the device do less work than the upper layers request. DAX is a separate path that removes the page cache and the block layer for data.
:::

## Follow the time to select the layer

![D13-2. One observation at a time leads to a layer](../diagrams/graphviz/D13-2-decision.dot)

::: notes
PSI is /proc/pressure/io. The first question already removes many cases: an application that "is slow on disk" often waits for a lock or for the CPU. The second separates waiting in software from waiting for a device: a task blocked in balance_dirty_pages() or in a journal commit has no request of its own. The third uses the block_rq_insert and block_rq_issue events. Module 15 gives the commands for each question, and Lab 15 follows this tree on a prepared system.
:::

## Fewer, larger, aligned operations come first

| Card | I/O size and batching |
|---|---|
| Mechanism | Each call has a fixed cost: entry, checks, lookup, request |
| Setting | Larger buffers; `readv()`, `preadv2()`; `fallocate()` before a long write |
| Helps | Logs, copies, database pages, many small records |
| Hurts | Memory per stream; more data lost in a crash if you buffer in user space |
| Measure | `strace -c`, `/proc/PID/io`, request size in `iostat -x` |

Align direct I/O: `statx()` with `STATX_DIOALIGN` returns the memory and offset alignment.

::: notes
An unaligned small write costs a read as well: the page cache reads the rest of the block, and the device reads the rest of its physical sector or flash page. minimum_io_size and optimal_io_size in the queue directory describe the layout of the device or the RAID set. fallocate() reserves extents in one transaction: later writes do not allocate one block at a time. It does not write zeros: ext4 and XFS mark the extents unwritten, and convert them after the data reaches the disk.
:::

## fadvise tells the kernel what it can only guess

| Advice | What 7.4 does |
|---|---|
| `POSIX_FADV_SEQUENTIAL` | Doubles the readahead window of this file |
| `POSIX_FADV_RANDOM` | No readahead for this open file |
| `POSIX_FADV_WILLNEED` | Starts reading the range now, without a copy |
| `POSIX_FADV_DONTNEED` | Starts writeback, then drops *clean* pages |
| `POSIX_FADV_NOREUSE` | Access does not make the pages "hot" |

::: warning
`DONTNEED` keeps dirty pages. Call `fdatasync()` first, or the call has no effect on data that you just wrote.
:::

::: notes
The code is generic_fadvise() in mm/fadvise.c. SEQUENTIAL and RANDOM act on the open file, so another process that opens the same file is not affected. DONTNEED drops only full pages inside the range and can remove pages that another process uses. For a backup or a media scanner, DONTNEED or RWF_DONTCACHE protects the cache of the other processes. Measure with cachestat(2) or with the counters of cgroup memory.stat.
:::

## io_uring removes system calls, then per-call setup

| Card | io_uring |
|---|---|
| Mechanism | Two rings shared with the kernel: many operations for one call |
| Setting | Batches; `IORING_REGISTER_BUFFERS`, `IORING_REGISTER_FILES` |
| | `IORING_SETUP_SINGLE_ISSUER` with `DEFER_TASKRUN` |
| Helps | High request rates; many files in flight from one thread |
| Hurts | Complex code; a larger attack surface: many sandboxes forbid it |
| Measure | CPU time per I/O at the same depth |

At depth 1 without polling, it is about one system call per I/O, like `pread()`.

::: notes
A registered buffer is pinned once, so the kernel does not map user pages at each direct I/O. A registered file avoids the reference count of the descriptor table. DEFER_TASKRUN runs completion work when the application asks for completions, not in the middle of its code. The administrator can restrict the interface with the sysctl kernel.io_uring_disabled. Buffered I/O that would block goes to worker threads (io-wq), which costs more than a direct submission.
:::

## SQPOLL and IOPOLL exchange a CPU for latency

![D13-3. io_uring with a submission thread](../diagrams/mermaid/D13-3-uring-sqpoll.mmd)

::: notes
io_uring/sqpoll.c: the thread io_sq_thread() handles the submission queue and sleeps after sq_thread_idle milliseconds. IORING_SETUP_SQ_AFF pins it. IOPOLL is independent: completions are found by polling, without an interrupt. It needs direct I/O, a device with poll queues (nvme.poll_queues), and io_poll=1 in the queue directory. IORING_SETUP_HYBRID_IOPOLL sleeps first and polls at the end. On a system with one or two cores, a thread that spins takes the CPU from the application: measure with the application, not with fio alone.
:::

## Per-call flags select the behavior of one operation

| Flag of `preadv2()`, `pwritev2()` | Effect |
|---|---|
| `RWF_NOWAIT` | Return `EAGAIN` instead of waiting |
| `RWF_HIPRI` | Poll for the completion; direct I/O |
| `RWF_DSYNC`, `RWF_SYNC` | `fdatasync()` or `fsync()` for this write only |
| `RWF_ATOMIC` | All or nothing after power loss, within the limits of the device |
| `RWF_DONTCACHE` | Buffered I/O that leaves no pages in the cache |

- `RWF_ATOMIC`: ext4, XFS, block devices. `RWF_DONTCACHE`: also NFS.

::: notes
kiocb_set_rw_flags() in include/linux/fs.h checks the support and returns EOPNOTSUPP. RWF_ATOMIC can replace a double-write buffer or a journal of full pages in a database: read the unit sizes with statx() and STATX_WRITE_ATOMIC. The device must report atomic write units, else the minimum and maximum are zero. RWF_DONTCACHE starts writeback at once and drops the pages after completion: throughput stays steady on large streams, but a second read goes to the device.
:::

## The fastest copy moves no data

| Method | Data path | Limit |
|---|---|---|
| `read()` + `write()` | Two copies through user space | None |
| `splice()`, `sendfile()` | Pages move through a pipe | One side is a pipe or a socket |
| `copy_file_range()` | Reflink, server-side copy, or in-kernel copy | Same filesystem, or same type for NFS and SMB |
| `FICLONE` (reflink) | Shares the extents | btrfs, XFS; same filesystem |
| `mmap()` | No copy; page faults instead | Fault cost, `SIGBUS` on error |

::: notes
vfs_copy_file_range() in fs/read_write.c tries the filesystem method, then a clone, then splice. It returns EXDEV across filesystems that do not share the method; cp then falls back to read and write. A reflink makes a copy in constant time, but the first later write to a shared block allocates a new one: random writes to a cloned disk image fragment it. mmap is good for random reads of cached data; for a sequential scan of a large file, read() with large buffers often costs less than the faults.
:::

## VFS: keep names in memory, do not write on read

| Setting | Default | When to change it |
|---|---|---|
| `vm.vfs_cache_pressure` | 100 | Lower: keep dentries and inodes for many small files |
| `relatime` | On | Updates atime once a day, or after a change |
| `noatime` | Off | A read never dirties an inode: flash, snapshots |
| `lazytime` | Off | Timestamps stay in memory up to 12 hours |

- **Helps**: trees with many files; read-mostly data on flash
- **Hurts**: `vfs_cache_pressure=0` can cause an out-of-memory condition; `lazytime` loses timestamps in a crash
- **Measure**: `slabtop`, `/proc/sys/fs/dentry-state`, writes in `iostat` during a read-only load

::: notes
relatime_need_update() in fs/inode.c gives the rule: update when atime is not newer than mtime or ctime, or is 24 hours old. noatime implies nodiratime. On a copy-on-write filesystem with snapshots, an atime update copies metadata blocks, so noatime saves space too. lazytime writes the timestamps when the inode is written for another reason, at fsync(), or after dirtytime_expire_seconds. The divisor of the pressure is vfs_cache_pressure_denom, a recent sysctl.
:::

## Readahead turns many small reads into a few large ones

| Card | `read_ahead_kb` |
|---|---|
| Mechanism | The window grows with each sequential hit, up to the limit |
| Setting | `/sys/block/DEV/queue/read_ahead_kb`; default 128, or from `io_opt` |
| Helps | Sequential reads with a high latency per request: network disk, HDD, SD |
| Hurts | Random reads that look sequential; memory; latency of other readers |
| Measure | Request size, read rate, and `workingset_refault_file` |

For one program, prefer `posix_fadvise()`: the attribute changes every file on the device.

::: notes
blk_apply_bdi_limits() sets the default: 128 KiB, or twice optimal_io_size; a rotational disk without io_opt gets twice max_sectors_kb. Btrfs, NFS, and other filesystems have their own backing device: change /sys/class/bdi/MAJOR:MINOR/read_ahead_kb. The value is copied into file->f_ra when a file is opened, so reopen the file after a change. For mmap faults, the kernel reads around the faulting address within the same limit.
:::

## Large folios reduce the work per page

| Card | Large folios |
|---|---|
| Mechanism | One folio for many pages: one lookup, one lock, one LRU entry |
| Setting | Automatic: readahead and large writes select the order |
| Helps | Sequential buffered I/O, large mappings |
| Hurts | Small random writes in a large folio; memory fragmentation |
| Measure | CPU time per GiB; `mm_filemap_add_to_page_cache` (its `order` field) |

- With support in 7.4: ext4, XFS, btrfs, f2fs, EROFS, tmpfs, NFS, SMB, FUSE, block devices

::: notes
A filesystem opts in with mapping_set_large_folios() or a variant that bounds the order. The list comes from the callers in the 7.4 tree; some of them have conditions, for example data journaling in ext4 or compression in f2fs. tmpfs uses the huge= mount option for its policy. There is no sysctl to tune: larger writes and an effective readahead window give larger folios. If the filesystem of an old kernel lacks support, the page cache works with single pages.
:::

## Dirty limits decide when writers wait

| Setting | Default | Meaning |
|---|---|---|
| `vm.dirty_background_ratio` | 10% | The flusher starts writing |
| `vm.dirty_ratio` | 20% | Writers are slowed down to the device speed |
| `vm.dirty_background_bytes`, `vm.dirty_bytes` | 0 | The same in bytes; replaces the ratio |
| `vm.dirty_expire_centisecs` | 3000 | Age at which a page must be written |
| `vm.dirty_writeback_centisecs` | 500 | Period of the flusher |

Lower: shorter stalls, less data to lose. Higher: more merging, fewer writes. One slow device: `/sys/class/bdi/MAJOR:MINOR/max_bytes` with `strict_limit`.

::: embedded
With much RAM and slow flash, 20% is many seconds of writes: set the limits in bytes.
:::

::: notes
The ratio applies to available memory, not to total RAM. Throttling starts before the hard limit: balance_dirty_pages() begins at the middle between the two thresholds. A task that writes to a fast disk can wait because of a slow USB device; the bdi limits prevent that. drop_caches is a test tool: it frees clean pages only, and a periodic drop_caches in production destroys the cache that you paid for. The bytes and ratio forms exclude each other.
:::

## The filesystem decides whether data is contiguous

| Card | Allocation |
|---|---|
| Mechanism | Delayed allocation: choose the blocks at writeback, when the size is known |
| Setting | On by default in ext4 and XFS; `fallocate()`; XFS `allocsize=`; stripe options |
| Helps | Parallel writers, growing files, RAID |
| Hurts | Free space above 90%; many `fsync()` calls defeat the delay |
| Measure | `filefrag -v`, `xfs_io -c fiemap`, request size |

- RAID: `mkfs.ext4 -E stride=,stripe-width=`, `mkfs.xfs -d su=,sw=`. Both read the values from the device when it reports `optimal_io_size`.

::: notes
A write that covers a full RAID stripe needs no read of the old parity. The alignment must hold from the partition to the filesystem: check alignment_offset and the partition start. For a file that grows in small steps, such as a log or a recording, preallocate with fallocate() and FALLOC_FL_KEEP_SIZE. Copy-on-write filesystems fragment files with random overwrites: btrfs offers chattr +C for new files, which also disables checksums.
:::

## The journal gives consistency; its cost depends on fsync()

| Setting (ext4) | Effect | Durability |
|---|---|---|
| `data=ordered` (default) | Data before metadata | No stale blocks after a crash |
| `data=writeback` | No order | Old data can appear in a file |
| `data=journal` | Data written twice; deprecated | Data and metadata |
| `commit=N` | Seconds between commits, default 5 | Up to N seconds more to lose |
| External journal | Commits go to another device | Two devices to protect |

- Many threads that call `fsync()` share one commit: group your commits in the application too

::: notes
A commit costs journal writes and usually two cache flushes, or one flush and a FUA write. jbd2 merges concurrent callers into one transaction; max_batch_time (15 ms) lets a commit wait for others. XFS has one log per filesystem, sized at mkfs time, and logbsize for its buffers. data=journal prints a deprecation warning at mount: its removal is announced for January 2028. An application gains more from one fdatasync() for 100 records than from any mount option. The lab measures the cost of each sync policy on an emulated NVMe device.
:::

## Tell flash which blocks are free, and write less

| Setting | Mechanism | Cost |
|---|---|---|
| `fstrim` once a week | Discards all free space in one pass | A burst of discards |
| `discard` mount option | Discards after each commit; asynchronous in btrfs | Latency on devices with slow trim |
| Compression: btrfs, f2fs, EROFS, SquashFS | Fewer bytes written and read | CPU; random overwrites |
| `chattr +C`, preallocation | Fewer copy-on-write updates | No checksums in btrfs |

- **Measure**: `discard_max_bytes`, the discard columns of `iostat -x`, and the wear counters of the device

::: notes
Without discard, the device treats deleted data as valid and copies it during garbage collection: write amplification grows and sustained write speed falls. discard_max_bytes is writable, and a lower value cuts one long discard into several, which protects read latency. zstd and lzo differ in CPU cost: on a slow core, decompression can be slower than the flash. dm-crypt blocks discards by default (allow_discards), because they reveal which blocks are unused.
:::

## Plugging collects neighbors before the driver sees them

![D13-4. Plugging and merging](../diagrams/svg/D13-4-plug-merge.svg)

::: notes
Functions: blk_start_plug(), blk_attempt_plug_merge(), blk_mq_sched_bio_merge(), elv_merge() and elv_attempt_insert_merge(). BLK_MAX_REQUEST_COUNT and BLK_PLUG_FLUSH_SIZE are in block/blk-mq.h and blk-mq.c. A plug belongs to a task: fs/ and io_uring use it around batches; a driver author does not. nomerges=1 keeps only the cheap one-hit check, nomerges=2 disables all merging. Set it only for random I/O at high rates, where the lookup always fails.
:::

## Queue depth and request size compete with latency

| Setting | Higher | Lower |
|---|---|---|
| `nr_requests` | More to sort and merge | Less waiting behind other requests |
| `async_depth` | Writes can fill the queue | Room for reads; needs a scheduler |
| `max_sectors_kb` | Fewer commands, better throughput | Shorter commands: a small read waits less |
| `wbt_lat_usec` | Writeback is less limited | Reads are protected |

- **Measure**: `aqu-sz` and `r_await` in `iostat -x`; p99 of the reads; total throughput
- By Little's law, a longer queue with the same rate means only a longer wait

::: notes
max_sectors_kb is limited by max_hw_sectors_kb; the default is at most 4 MiB, more when the device reports a larger optimal_io_size. On a slow SD card, one command of 4 MiB occupies the device for a long time, and nothing can interrupt it. nr_requests above the tag set depth is refused without a scheduler. Appendix E lists every attribute of the queue directory with its default and its effect.
:::

## Completion: the right CPU, or no interrupt at all

| Setting | Values | Effect |
|---|---|---|
| `rq_affinity` | 0, **1**, 2 | Complete anywhere; near the submitter; on its CPU |
| `/proc/irq/N/smp_affinity` | CPU mask | NVMe: managed by the kernel, not writable |
| `nvme.poll_queues=N` | At module load | Queues without interrupts, for polling |
| `io_poll` | Read-only result | 1 when the queue has poll queues |

- **Helps**: polling saves an interrupt and a context switch per I/O, on fast devices
- **Hurts**: a polling CPU is 100% busy; useless when the device takes milliseconds
- **Measure**: `/proc/interrupts`, CPU time per I/O, p50 at depth 1

::: notes
blk_mq_complete_need_ipi() implements rq_affinity. The value 1 avoids an inter-processor interrupt when both CPUs share a cache. In 7.4, a write to io_poll does not enable polling: queue_poll_store() accepts it only when the driver has poll queues, and ignores the value. Old guides set io_poll=1 and see no effect. On a NUMA machine, run the application on the node of the device: /sys/block/DEV/device/numa_node for NVMe.
:::

## Three ways to protect reads from writeback

| | `wbt` | I/O priority | Scheduler |
|---|---|---|---|
| Limits | Buffered writes, discards | The order of requests | Depends: Module 14 |
| Setting | `wbt_lat_usec`: 2 ms, or 75 ms for a disk | `ionice`, `io.prio.class` | `scheduler` |
| Needs | `CONFIG_BLK_WBT_MQ` | `bfq` or `mq-deadline` | |
| Ignores | Direct writes | Buffered writes with `ionice` | |

- `wbt` watches the best read latency in windows of 100 ms. A miss halves the number of writes in flight.
- `0` disables it, `-1` restores the default

::: notes
block/blk-wbt.c is a CoDel-like controller: it acts on the minimum latency of a window, so one slow read does not trigger it. The window becomes shorter while the target is missed. wbt counts background writeback, normal writeback, and memory reclaim separately. bfq disables wbt by default. debugfs shows the state in rqos/wbt/. The exact depth steps come from rq_depth_calc_max_depth() in block/blk-rq-qos.c; "halves" is the rule for a queue deeper than one.
:::

## cgroup v2 gives four kinds of guarantee

| File | Guarantee | Use |
|---|---|---|
| `io.max` | Never more than N bytes/s or IOPS | Hard limit, even when the disk is idle |
| `io.latency` | Peers slow down when this group misses its target | Protect one service |
| `io.weight` + `io.cost.qos` | Shares in proportion, idle time redistributed | Many containers |
| `io.prio.class` | Sets the priority class of the group | With `mq-deadline` or `bfq` |

- Buffered writes are charged to their cgroup only with the `memory` **and** `io` controllers, on ext2, ext4, XFS, btrfs, and f2fs
- **Measure**: `io.stat`, `io.pressure`, and the latency of the protected group

::: notes
io.cost computes the cost of each request from a linear model of the device: calibrate it with tools/cgroup/iocost_coef_gen.py, then enable io.cost.qos in the root. It is off by default. io.latency targets are in microseconds; set them somewhat above the unloaded latency. On another filesystem, writeback is charged to the root cgroup and escapes io.max. An inode belongs to one cgroup for writeback: a file written by two groups is charged to the majority writer.
:::

## Device: match its queues, cache, and sector size

| Setting | Effect |
|---|---|
| Queue depth: `device/queue_depth` (SCSI) | More parallelism in the device, more wait |
| Write cache: `queue/write_cache` | What the kernel *believes*: `write through` stops flushes |
| Sector format: `nvme format`, 4 KiB | No read-modify-write for 512-byte writes |
| Write hints: `F_SET_RW_HINT`, write streams | Data with the same lifetime in the same flash blocks |
| Link and power: `lspci -vv`, runtime PM | A link at half width halves the throughput |

::: warning
`write_cache` does not change the device. Setting `write through` on a disk with a volatile cache loses data at power loss.
:::

::: notes
A low-level format erases the device. Hints reach the device only when it supports streams or data placement (max_write_streams); requests with different hints do not merge. A device with power loss protection usually reports no volatile cache, and the kernel then sends no flush: check write_cache before you search for flush costs. Autonomous power states add latency to the first request after an idle period: a benchmark at full load does not show it.
:::

## Memory: avoid the I/O, or avoid the page cache

| Card | zram | zswap | DAX |
|---|---|---|---|
| Mechanism | Compressed RAM disk for swap | Compressed cache before a swap device | Files mapped from memory-like storage |
| Setting | `zramctl`, `swapon` | `zswap.enabled=1` | `-o dax` |
| Helps | No swap on flash | Servers with a swap SSD | Persistent memory, virtiofs |
| Hurts | CPU time, worse near exhaustion | CPU time; needs a swap device | Loads wait for the medium |

- `vm.swappiness` (0 to 200, default 60): above 100, prefer reclaim of anonymous memory. Useful with zram.
- Swap on zram: `vm.page-cluster=0`

::: notes
Reclaim decides between file pages and anonymous pages. When swap is compressed RAM, swapping is cheaper than reading a file page again from slow flash, which justifies a swappiness above 100. page-cluster=3 reads eight pages for each swap fault: useful for a disk, waste for zram. DAX filesystems in 7.4: ext2, ext4, XFS, virtiofs, EROFS. DAX removes the page cache and the copy, and it needs a block size equal to the page size. Watch PSI memory and the counters pswpin and pswpout.
:::

## Embedded flash: fewer writes, bounded loss, fast boot

- **Root read-only**: EROFS or SquashFS; writable data on its own partition
- **Write less**: `noatime`, logs in `tmpfs`, larger batches, `commit=` within the accepted loss
- **Power loss**: test with real cuts. `fsync()` is only as good as the cache of the card.
- **f2fs**: `fsync_mode=posix`, `checkpoint_merge`, `background_gc=on` with `gc_merge`
- **UBIFS**: `compr=lzo` or `zstd`, `bulk_read` for sequential reads, `sync` only if you must
- **Boot**: read order, `initramfs` size, compression that suits the CPU

::: embedded
eMMC and SD have one hardware queue. `cp` of a large file makes the whole system wait: limit the writer with `io.max` or lower the dirty limits.
:::

::: notes
drivers/mmc/core/queue.c sets nr_hw_queues to 1, so mq-deadline is the default. The depth depends on the command queue of the card. Write amplification is the ratio between flash writes and host writes: small synchronous writes to a card with large erase units can multiply it. Read the wear with mmc extcsd read. The recommended settings here are starting points from the filesystem documentation; the measurement on the product decides.
:::

## Some settings buy speed with your data

| Setting | What you lose |
|---|---|
| `nobarrier`, `barrier=0` | Order between the journal and the data after a power loss |
| `write_cache` = `write through` on a volatile cache | Everything that the device had not written |
| `eatmydata`, `fsync=off` in a database | Durability of every transaction |
| `data=writeback` | Old content can appear in new files |
| QEMU `cache=unsafe` | The guest's flushes: a host crash corrupts the guest |

- Correct uses: throwaway test VMs, CI, a build directory, an image that you can recreate

::: warning
The filesystem can look healthy for months. The corruption appears after one power failure, far from the change.
:::

::: notes
ext4, btrfs, and f2fs still accept nobarrier in 7.4; XFS has no such option. eatmydata is a preloaded library that replaces fsync() and similar calls with functions that return success. These settings are fast because the flush is the slow part: the measurement of Lab 13 shows its share. If the storage has power loss protection, it usually reports a write-through cache already and the flush is free: you do not need the dangerous option.
:::

## Recipes are starting points: measure each line

| Workload | Start with |
|---|---|
| Database | Direct I/O, `fdatasync()` groups, `none` or `mq-deadline`, own log device |
| Boot | EROFS, small initramfs, readahead of a recorded file list |
| Media stream | Large reads, `SEQUENTIAL`, `DONTNEED` behind the reader, `fallocate()` for recording |
| Logging | Buffer in memory, `fdatasync()` by time, preallocate, rotate |
| Containers | `io.weight` with io.cost, `io.max` for the noisy one, `memory` + `io` |
| Mixed, latency first | Lower dirty limits, `wbt`, smaller `max_sectors_kb`, scheduler tests |

::: notes
Each row combines points of this module. Do not apply a row as a block: apply the first item, measure, continue. For a database, read the vendor's advice about the filesystem and the sync method, then check it against your kernel version. For boot, the list of files comes from a trace of one boot; the readahead program then issues WILLNEED in disk order. For the last row, the scheduler choice follows the tree of Module 14.
:::

## Lab 13: apply five optimizations, one at a time

1. Larger writes
2. Group commit: one `fdatasync()` for several records
3. Preallocation
4. Readahead for a scan
5. Dirty limits in bytes, seen from a reader

For each one, write: hypothesis, before, after, spread, and **what a crash can lose now**.

Files: `labs/lab13/`. Time: 45 minutes.

::: notes
The program of the lab writes a log of small records and scans it. The runs are short, and the disk is emulated: the ratio between two cases is the lesson, not the values. The first optimization does not change the number of writes to the disk, only the system calls: this null result is a result, and it goes into the table. The solution contains the script and a discussion, not a table of numbers to match.
:::

## Key takeaways

- Remove I/O first, then merge it, then order it
- One change at a time, with a baseline and a spread
- `io_uring` saves CPU at high rates; it does not make a slow device fast
- Dirty limits in bytes bound both stalls and data loss
- `fsync()` cost is real: share commits instead of disabling flushes
- `ionice` does not protect against buffered writes: `io.max`, `wbt`, or `io.prio.class` can
- Each setting needs a comment with its measurement

::: notes
Ask each participant to name one setting on their product that nobody can explain. The best result of this module is often a removed setting. The kernel defaults changed a lot in recent years: large folios, readahead from optimal_io_size, and the default schedulers replaced old manual tuning, so a configuration from an old kernel deserves a new test after each upgrade.
:::

## Quiz

1. A program writes 100-byte records and calls `fsync()` after each one. What do you change first?
2. After `echo 1 > queue/io_poll`, nothing changes. Why?
3. `posix_fadvise(DONTNEED)` after a large write leaves the pages in the cache. Why?
4. Which two settings make a writer wait earlier, and why can that improve the system?
5. A colleague sets `write_cache` to `write through`: `fsync()` is ten times faster. What do you ask?

::: notes
1. The sync policy: one fdatasync() per group of records, with larger writes; tell the product owner what a crash can lose. 2. The driver has no poll queues, and 7.4 ignores or refuses the write; load nvme with poll_queues. 3. The pages are dirty: DONTNEED starts their writeback but drops only clean ones; call fdatasync() first. 4. dirty_background_bytes and dirty_bytes: shorter device queues, shorter stalls, less data at risk. 5. Is the cache of the device volatile? If yes, the setting removed the flush, and acknowledged data can be lost.
:::
