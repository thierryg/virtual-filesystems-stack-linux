# F. Tracepoints and tracing scripts

Reference for Linux 7.4. The names and the fields come from `/sys/kernel/tracing/events` of the debug kernel in the lab VM. The meaning comes from the code that calls each tracepoint.

- A tracepoint exists only when its code is built in or loaded. Load `ext4`, `nfs`, or `fuse` before you look for their events.
- Tracepoints are quite stable, but no rule protects them. Read `format` before you write a script for another version.
- Fields such as `dev` hold a number. `trace-cmd` and `trace_pipe` print it as `major,minor`; the writeback events print the name of the BDI, for example `8:0`.

```sh
ls /sys/kernel/tracing/events                                 # the systems
cat /sys/kernel/tracing/events/block/block_rq_issue/format    # the fields of one event
trace-cmd list -e | grep '^jbd2:'                             # the events of one system
bpftrace -lv 'tracepoint:block:block_rq_issue'                # fields for bpftrace
```

| System | Events | What it shows |
|---|---|---|
| `syscalls` | 2 per call | Time and arguments at the system call boundary |
| `filemap` | 7 | Page cache: folios added and removed, faults, write errors |
| `readahead` | 4 | Size of each readahead window |
| `writeback` | 27 | Dirty inodes, flusher work, throttling of writers |
| `ext4` | 129 | Allocation, extents, `fsync()`, fast commit |
| `jbd2` | 21 | Life of a transaction, checkpoint |
| `iomap` | 14 | Buffered and direct I/O of filesystems on iomap |
| `block` | 25 | Bios and requests |
| `nfs`, `nfs4` | 106, 120 | Client operations, and each NFSv4 operation |
| `sunrpc` | 138 | RPC tasks, transports, timeouts |
| `fuse` | 3 | Life of a request |

## F.1 One request, event by event

A buffered write followed by `fsync()` on ext4 gives this order. Use it as a map: find the last event that you see, and you know which layer has the data.

| Step | Event | Layer |
|---|---|---|
| 1 | `syscalls:sys_enter_write` | System call |
| 2 | `ext4:ext4_da_write_begin`, `writeback:writeback_dirty_folio` | Page cache |
| 3 | `syscalls:sys_enter_fsync`, `ext4:ext4_sync_file_enter` | Filesystem |
| 4 | `ext4:ext4_writepages`, `ext4:ext4_allocate_blocks` | Block allocation |
| 5 | `block:block_bio_queue` | Block layer entry |
| 6 | `block:block_getrq`, `block:block_rq_insert` | Request, scheduler |
| 7 | `block:block_rq_issue` | Driver |
| 8 | `block:block_rq_complete` | Completion |
| 9 | `jbd2:jbd2_start_commit` … `jbd2:jbd2_end_commit` | Journal |
| 10 | `ext4:ext4_sync_file_exit` | Return |

`writeback-events.sh` records exactly this sequence.

## F.2 block

Event names start with `block_`, except the zone events. `rwbs` is a short text, see below.

| Event | When |
|---|---|
| `block_bio_queue` | A bio enters the block layer. First event for any disk I/O |
| `block_split` | A bio is larger than a limit of the queue and is cut |
| `block_bio_remap` | A stacked driver or a partition gives the bio another device and sector |
| `block_plug`, `block_unplug` | A task starts to keep requests; it releases `nr_rq` of them |
| `block_bio_backmerge`, `block_bio_frontmerge` | A bio joins an existing request, at its end or its start |
| `block_rq_merge` | Two requests become one |
| `block_getrq` | A request is allocated for a bio |
| `block_rq_tag_wait` | No free tag: the task sleeps. The queue depth is the limit |
| `block_rq_insert` | A request goes into the scheduler or a software queue. Absent for direct dispatch |
| `block_rq_issue` | The request goes to the driver. **Start of the device time** |
| `block_rq_requeue` | The driver could not take the request |
| `block_rq_complete` | Completion. **End of the device time**; can occur more than once for one request |
| `block_rq_error` | Completion with an error |
| `block_bio_complete` | All parts of a bio are complete |
| `block_io_start`, `block_io_done` | Accounting of a request starts and ends: the numbers of `/proc/diskstats` |
| `block_rq_remap` | A request is given to another device |
| `block_touch_buffer`, `block_dirty_buffer` | A buffer head is used or made dirty: metadata |
| `blkdev_zone_mgmt` | Zone command: reset, open, close, finish |
| `disk_zone_wplug_add_bio`, `blk_zone_wplug_bio` | A write waits in the zone plug, then leaves it |
| `blk_zone_append_update_request_bio` | The device returned the sector of a zone append |

Letters of `rwbs`, from `blk_fill_rwbs()` in `kernel/trace/blktrace.c`:

| Position | Letters |
|---|---|
| Before the operation | `F`: flush first (`REQ_PREFLUSH`) |
| Operation | `R` read, `W` write, `D` discard, `DE` secure erase, `F` flush, `Z…` zone command, `N` other |
| After the operation | `F` FUA, `A` readahead, `S` sync, `M` metadata, `U` atomic |

`FWFSM` is therefore a write with a flush before it and FUA, synchronous, metadata: the commit block of a journal.

The schedulers and the throttling have their own systems when they are built: `kyber` (latency of a domain, depth changes) and `wbt` (state of writeback throttling).

## F.3 filemap and readahead

| Event | When |
|---|---|
| `mm_filemap_get_pages` | A buffered read looks for folios: every read, hit or miss |
| `mm_filemap_add_to_page_cache` | A new folio: a miss, or a write to a new page. `order` is the folio size |
| `mm_filemap_delete_from_page_cache` | Reclaim, truncate, or invalidation |
| `mm_filemap_fault` | A page fault in `filemap_fault()` |
| `mm_filemap_map_pages` | Fault-around: several cached pages are mapped at once |
| `filemap_set_wb_err` | A write error is recorded in the mapping |
| `file_check_and_advance_wb_err` | An open file reports the error and moves its cursor |
| `readahead:page_cache_sync_ra` | A read misses the cache |
| `readahead:page_cache_async_ra` | A read reaches the mark: the next window starts before it is needed |
| `readahead:page_cache_ra_order`, `page_cache_ra_unbounded` | The window is allocated: large folios, or single pages |

## F.4 writeback

The names start with `writeback_`, except those with a star.

| Group | Events |
|---|---|
| Inode becomes dirty: who, with which flags | `mark_inode_dirty`, `dirty_inode_start`, `dirty_inode`, `dirty_inode_enqueue`, `lazytime` |
| Folio becomes dirty, is written, is waited for | `dirty_folio`, `wbc_writepage`\*, `folio_wait_writeback`\* |
| One work item of the flusher, with its `reason` | `queue`, `exec`, `start`, `written`, `wait`, `pages_written`, `wake_background` |
| One inode is written: data, then the inode | `queue_io`, `single_inode_start`, `single_inode`, `write_inode_start`, `write_inode`, `sb_inodes_requeue` |
| Inodes with I/O in flight, for `sync()` | `sb_mark_inode_writeback`\*, `sb_clear_inode_writeback`\* |
| Throttling: `pause` is the sleep of the writer, in ms | `balance_dirty_pages`\*, `bdi_dirty_ratelimit`\*, `global_dirty_state`\* |
| A new device | `bdi_register` |

`reason` is one of `background`, `vmscan`, `sync`, `periodic`, `fs_free_space`, `forker_thread`, `foreign_flush`, `dontcache`. The text output shows the name; bpftrace shows the number in this order, from 0. A large number of `vmscan` means that reclaim waits for writeback.

## F.5 ext4

The names start with `ext4_`. The table gives the events for daily use, by question.

| Question | Events |
|---|---|
| How long is `fsync()`, and is it a data sync? | `sync_file_enter` (`datasync`), `sync_file_exit` |
| What does writeback do? | `writepages`, `writepages_result`, `da_write_folios_start`, `da_write_folios_end`, `da_write_pages_extent` |
| Buffered writes | `da_write_begin`, `da_write_end`; without delayed allocation, `write_begin`, `write_end` |
| Reservation for delayed allocation | `da_reserve_space`, `da_update_reserve_space`, `da_release_space` |
| Which blocks were allocated? | `request_blocks`, `allocate_blocks`, `free_blocks`, `mballoc_alloc`, `mballoc_prealloc` |
| Preallocation | `mb_new_inode_pa`, `mb_new_group_pa`, `mb_release_inode_pa`, `discard_preallocations` |
| Block of a file offset | `ext_map_blocks_enter`, `ext_map_blocks_exit`; indirect blocks: `ind_map_blocks_*` |
| Extent status cache | `es_lookup_extent_exit` (`found`), `es_insert_extent`, `es_shrink` |
| Who starts a transaction? | `journal_start_sb`, `journal_start_inode` (`ip` is the caller) |
| Fast commit | `fc_commit_start`, `fc_commit_stop`, `fc_stats`; the reasons for a full commit: `fc_ineligible_rc` |
| Inodes | `request_inode`, `allocate_inode`, `free_inode`, `evict_inode`, `load_inode` |
| Space operations | `fallocate_enter`, `punch_hole`, `zero_range`, `collapse_range`, `insert_range`, `truncate_enter`, `unlink_enter` |
| Discard | `discard_blocks`, `trim_extent`, `trim_all_free` |
| After the first mount | `lazy_itable_init`, `prefetch_bitmaps` |
| Regular files on iomap | `iomap_*` |
| Problems | `error` (`function`, `line`), `shutdown` |

## F.6 jbd2

| Event | When |
|---|---|
| `jbd2_handle_start`, `jbd2_handle_extend`, `jbd2_handle_restart` | An operation asks for journal space |
| `jbd2_handle_stats` | The operation ends: duration (`interval`, in jiffies) and number of blocks |
| `jbd2_start_commit` | The journal thread takes the running transaction |
| `jbd2_commit_locking`, `jbd2_commit_flushing`, `jbd2_commit_logging` | Phases: close to new handles, write the data, write the log |
| `jbd2_submit_inode_data` | Ordered mode: data of one inode is written before the commit |
| `jbd2_end_commit` | The commit block is written |
| `jbd2_run_stats` | Time in each phase: the first event to read when `fsync()` is slow. The text output is in ms, the raw fields in jiffies |
| `jbd2_drop_transaction` | A transaction leaves the checkpoint list |
| `jbd2_checkpoint`, `jbd2_checkpoint_stats` | Blocks go to their final place to free the log |
| `jbd2_update_log_tail`, `jbd2_write_superblock` | The log is shorter; its superblock is written |
| `jbd2_lock_buffer_stall` | A handle waited for a buffer that is being written |
| `jbd2_shrink_*` (4 events) | Memory pressure frees checkpointed buffers |

## F.7 nfs, nfs4, and sunrpc

`nfs` traces the VFS side for all versions. `nfs4` traces the operations of version 4. Enable `nfs4:nfs4_xdr_status` and `nfs:nfs_xdr_status` first: they show each error that the server returned.

| Question | Events |
|---|---|
| Open, and close-to-open | `nfs_atomic_open_enter/exit`, `nfs4_open_file`, `nfs4_close`, `nfs4_cached_open` (no message to the server) |
| Attributes and revalidation | `nfs_revalidate_inode_enter/exit`, `nfs_getattr_enter/exit`, `nfs_lookup_revalidate_enter/exit`, `nfs4_getattr` |
| Why was the cache dropped? | `nfs_set_cache_invalid`, `nfs_invalidate_mapping_enter/exit`, `nfs_size_wcc` |
| Read | `nfs_aop_readahead`, `nfs_initiate_read`, `nfs_readpage_done`, `nfs4_read` |
| Write and commit | `nfs_writepages`, `nfs_initiate_write`, `nfs_writeback_done` (`stable`), `nfs_initiate_commit`, `nfs_commit_done` |
| `fsync()` | `nfs_fsync_enter/exit` |
| Direct I/O | `nfs_direct_write_*`, `nfs_direct_commit_complete` |
| Errors | `nfs_write_error`, `nfs_commit_error`, `nfs_comp_error`, `nfs_pgio_error`, `nfs_set_inode_stale` |
| Delegations | `nfs4_set_delegation`, `nfs4_cb_recall`, `nfs4_delegreturn`, `nfs4_reclaim_delegation` |
| Sessions and recovery | `nfs4_sequence_done`, `nfs4_renew`, `nfs4_state_mgr`, `nfs4_state_mgr_failed`, `nfs4_reclaim_complete` |
| Locks | `nfs4_get_lock`, `nfs4_set_lock`, `nfs4_unlock` |
| Copy on the server | `nfs4_copy`, `nfs4_clone`, `nfs4_cb_offload` |
| pNFS | `nfs4_layoutget`, `nfs4_pnfs_read`, `nfs4_pnfs_write`, `pnfs_mds_fallback_*` |
| Deleted open files | `nfs_sillyrename_unlink` |
| Mount options | `nfs_mount_option`, `nfs_mount_assign`, `nfs_mount_path` |
| Time of each RPC | `sunrpc:rpc_stats_latency` (`backlog`, `rtt`, `execute`, in µs) |
| Lost server | `sunrpc:xprt_timer`, `sunrpc:rpc_task_sleep` |

## F.8 fuse

| Event | When | Interval to the next one |
|---|---|---|
| `fuse_request_send` | The kernel queues a request (`opcode`, `len`) | Wait for a free server thread |
| `fuse_request_sent` | A server thread took it, by `read()` or by io_uring | Work of the server |
| `fuse_request_end` | The answer arrived (`error`) | |

`unique` identifies the request in all three. The server sees the same number, so it can write it in its own log.

## F.9 Commands to start with

All of these ran in the lab VM. Stop them with Ctrl-C, or add `-c 'command'`.

```sh
bpftrace -e 'tracepoint:block:block_rq_issue { @[comm, args.rwbs] = count(); }'
bpftrace -e 'tracepoint:block:block_rq_issue { @kib = hist(args.bytes / 1024); }'
bpftrace -e 'tracepoint:block:block_rq_tag_wait { @[kstack] = count(); }'
bpftrace -e 'tracepoint:writeback:writeback_start { @[args.reason] = count(); }'
bpftrace -e 'tracepoint:writeback:balance_dirty_pages { @pause_ms[comm] = hist(args.pause); }'
bpftrace -e 'tracepoint:filemap:mm_filemap_add_to_page_cache { @order = lhist(args.order, 0, 10, 1); }'
bpftrace -e 'tracepoint:ext4:ext4_journal_start_sb { @[ksym(args.ip)] = count(); }'
trace-cmd record -e jbd2:jbd2_run_stats -e ext4:ext4_sync_file_enter -e ext4:ext4_sync_file_exit
```

## F.10 Scripts of the course

They are in `src/11-tracing`; the `README.md` there gives the options and the limits.

| Script | Question | Used in |
|---|---|---|
| `read-graph.sh` | Which functions does one `pread()` call, cold or warm? | Module and Lab 01 |
| `dcache-lookups.bt` | Lookups: hit or miss, RCU-walk or ref-walk? | Module and Lab 03 |
| `open-latency.bt` | How long is the walk of `open()`? | Module and Lab 03 |
| `writeback-events.sh` | What happens between `write()`, `fsync()`, the journal, and the flush? | Module and Lab 04 |
| `readahead.bt` | How does the readahead window grow? | Module 04 |
| `dirty-pages.sh` | How much data is dirty, over time? | With Module 04 |
| `read-layers.bt` | `vfs_read()` and `filemap_read()`: time on a hit and on a miss | With Modules 04 and 15 |
| `fsync-latency.bt` | How long is `fsync()`, and which requests does it send? | With Modules 04 and 15 |
| `block-latency.bt` | Is the time spent above the device, or in it? | With Modules 07 and 15 |
| `labs/lab02/solution/lifetime.bt` | When do `file`, `dentry`, and `inode` disappear? | Lab 02 |
| `labs/lab15/solution/layers.bt`, `rqtime.bt` | Which layer is slow? | Lab 15 |
| `labs/lab20/solution/where.bt` | System call, layer, and time for one process | Lab 20 |

Three rules for any probe:

1. Compare the result with and without the probe; on a cached read, the probe costs more than the read.
2. No event is no proof: the compiler can inline a function in one caller only.
3. Prefer a tracepoint to a kprobe, and a counter in `/proc` or `/sys` to both.
