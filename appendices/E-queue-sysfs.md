# E. Block queue sysfs attributes and scheduler tunables

Reference for Linux 7.4: every file of `/sys/block/DEV/queue/`, then the tunables of each scheduler. Sources: `block/blk-sysfs.c`, `block/blk-settings.c`, the scheduler files, and `Documentation/ABI/stable/sysfs-block`.

- **RW**: root can change it at run time. **RO**: the driver or the block layer decides.
- *Device* in the default column means that the driver reports the value.
- A change is lost at reboot or when the device is removed. Use a udev rule or an init script.
- Partitions have no `queue/` directory: the settings belong to the whole disk.

```sh
grep -H . /sys/block/nvme0n1/queue/* 2>/dev/null       # everything for one disk
lsblk --topology --discard --zoned                     # the most useful limits
```

## E.1 Scheduling and queue depth

These files exist for request-based (blk-mq) devices only.

| Attribute | | Default | Effect |
|---|---|---|---|
| `scheduler` | RW | `mq-deadline` for one hardware queue or shared tags, else `none` | Lists the available schedulers, the active one in brackets. A write loads the module, freezes the queue, and switches. All tunables return to their defaults. `EBUSY`: another change is in progress |
| `nr_requests` | RW | `none`: the driver's queue depth. Scheduler: 2 × min(depth, 128) | Requests that can exist at once. Minimum 4. Maximum: the queue depth with `none`, 2048 with a scheduler |
| `async_depth` | RW | `none`, `mq-deadline`: `nr_requests`. `kyber`, `bfq`: 75% | Tags available to everything except reads. Capped at `nr_requests`. A write fails with `none`. Rescaled when `nr_requests` changes. New as a queue attribute (ABI dated August 2025) |
| `rq_affinity` | RW | 1 | CPU of the completion. 0: the CPU of the interrupt. 1: a CPU that shares a cache with the submitter. 2: exactly the submitting CPU |
| `nomerges` | RW | 0 | 0: all merges. 1: only the cheap one-hit check. 2: no merging |
| `io_timeout` | RW | Driver, or 30000 ms | Time before the driver's timeout handler runs. Hidden when the driver has no handler |
| `wbt_lat_usec` | RW | 2000 non-rotational, 75000 rotational; 0 with `bfq` | Read latency target of writeback throttling. 0: off. −1: back to the default. Needs `CONFIG_BLK_WBT` |

## E.2 Request size and segments

| Attribute | | Default | Effect |
|---|---|---|---|
| `max_sectors_kb` | RW | min(`max_hw_sectors_kb`, 4096), or more if `optimal_io_size` is larger | Largest data request for normal reads and writes. Smaller: shorter waits for others. 0 restores the default |
| `max_hw_sectors_kb` | RO | Device | Hardware limit of one request |
| `max_segments` | RO | 128, or device | Scatter-gather elements in one request |
| `max_segment_size` | RO | 65536, or device | Bytes in one element |
| `max_integrity_segments` | RO | 0, or device | Elements for protection data |
| `virt_boundary_mask` | RO | 0, or device | Elements must not leave a gap at this alignment (NVMe PRP lists) |
| `dma_alignment` | RO | 511, or device | Alignment mask of memory for direct I/O. `statx()` with `STATX_DIOALIGN` gives it to applications |
| `chunk_sectors` | RO | 0, or device | RAID chunk or zone size in 512-byte sectors: a request must not cross it |

## E.3 Block sizes and topology

| Attribute | | Default | Effect |
|---|---|---|---|
| `logical_block_size` | RO | 512, or device | Smallest unit of an I/O |
| `hw_sector_size` | RO | Same value | Old name of `logical_block_size` |
| `physical_block_size` | RO | Device | Smallest unit written without a read-modify-write |
| `minimum_io_size` | RO | Physical block size | Preferred minimum: the chunk of a RAID set |
| `optimal_io_size` | RO | 0: not reported | Preferred size: the full stripe. `mkfs` and the readahead default use it |

## E.4 Cache, durability, and data handling

| Attribute | | Default | Effect |
|---|---|---|---|
| `write_cache` | RW | Device | `write back` or `write through`: what the kernel *believes*. `write through` stops the flush commands. It does not change the device: dangerous with a volatile cache |
| `fua` | RO | Device | 1: the device accepts a write that reaches the media before completion |
| `stable_writes` | RW | 0; 1 when the driver needs it | 1: a page cannot change while it is written. Needed for checksums; writers of that page wait |
| `dax` | RO | Device | 1: direct access to memory-like storage |
| `rotational` | RW | Device | 1: hard disk. Used by `wbt`, `bfq`, the readahead default, swap, and filesystems such as btrfs |
| `atomic_write_max_bytes` | RO | 0: not supported | Largest request that the device writes entirely or not at all |
| `atomic_write_unit_min_bytes`, `atomic_write_unit_max_bytes` | RO | 0 | Size limits, powers of two, for one `RWF_ATOMIC` write |
| `atomic_write_boundary_bytes` | RO | 0: none | An atomic write must not cross this boundary |
| `max_write_streams` | RO | 0 | Number of write streams (data placement by lifetime) |
| `write_stream_granularity` | RO | 0 | Unit of a stream in the device, in bytes |

## E.5 Discard and write zeroes

| Attribute | | Default | Effect |
|---|---|---|---|
| `discard_granularity` | RO | Device | Allocation unit of the device; 0: no discard |
| `discard_max_bytes` | RW | `discard_max_hw_bytes` | Largest discard request. Lower it when long discards delay reads. Must be a multiple of the granularity |
| `discard_max_hw_bytes` | RO | Device | Hardware limit; 0: no discard |
| `max_discard_segments` | RO | 1, or device | Ranges in one discard command |
| `write_zeroes_max_bytes` | RO | Device | Largest write-zeroes command; 0: the kernel writes zero pages |
| `write_zeroes_unmap_max_hw_bytes` | RO | Device | Limit of write-zeroes with deallocation |
| `write_zeroes_unmap_max_bytes` | RW | Hardware value | 0 disables the deallocation; the only other accepted value is the hardware value |
| `discard_zeroes_data` | RO | Always 0 | Obsolete |
| `write_same_max_bytes` | RO | Always 0 | Obsolete |

## E.6 Zoned devices

| Attribute | | Default | Effect |
|---|---|---|---|
| `zoned` | RO | `none` | `none` or `host-managed` |
| `nr_zones` | RO | 0 | Number of zones |
| `zone_append_max_bytes` | RO | 0, or device | Largest zone append |
| `zone_write_granularity` | RO | 0, or device | Unit of a write in a sequential zone |
| `max_open_zones`, `max_active_zones` | RO | 0: no limit | Resources of the device. Visible on zoned devices only |
| `zoned_qd1_writes` | RW | 1 for a rotational zoned device | One write at a time for the whole device. Visible on zoned devices only |

## E.7 Readahead, statistics, and polling

| Attribute | | Default | Effect |
|---|---|---|---|
| `read_ahead_kb` | RW | 128; 2 × `optimal_io_size`; or 2 × `max_sectors_kb` for a rotational disk without it | Upper limit of the readahead window. Copied when a file is opened. The same value is in `/sys/class/bdi/` |
| `iostats` | RW | 1 | 0: no counters in `/proc/diskstats`; saves a little CPU time |
| `iostats_passthrough` | RW | 0 | 1: also count passthrough commands |
| `add_random` | RW | 0; 1 if the driver sets it | 1: completions add entropy to the random pool. The ABI text gives 1 as the default; in 7.4 the driver decides |
| `io_poll` | RO in practice | 1 with poll queues | Shows whether polling is possible. A write changes nothing: `EINVAL` without poll queues, ignored with them. Use the driver's parameter, such as `nvme.poll_queues` |
| `io_poll_delay` | RW | −1 | Fixed: kept for compatibility |

## E.8 Subdirectories, and files of the disk directory

| Path | Content |
|---|---|
| `queue/iosched/` | Tunables of the active scheduler (E.9); absent with `none` |
| `queue/crypto/` | Inline encryption: modes, key slots |
| `queue/independent_access_ranges/` | Sector ranges of each actuator |
| `integrity/` | Protection information: format, tag size, verification |
| `mq/N/` | One directory for each hardware queue: `cpu_list`, `nr_tags`, `nr_reserved_tags` |
| `stat`, `inflight` | The counters of `/proc/diskstats`; requests in flight, reads and writes |
| `alignment_offset`, `discard_alignment` | Distance to the natural alignment of the device |
| `diskseq` | Number that changes for each new disk, against name reuse |

## E.9 Scheduler tunables

All files are in `queue/iosched/` and are writable. `none` has no tunable.

### mq-deadline

| Tunable | Default | Effect |
|---|---|---|
| `read_expire` | 500 ms | Age at which a read starts the next batch |
| `write_expire` | 5000 ms | The same for writes |
| `writes_starved` | 2 | Read batches allowed before one write batch |
| `fifo_batch` | 16 | Requests in one batch. 1: lowest latency; larger: more throughput on a disk |
| `front_merges` | 1 | 0: do not search for a front merge |
| `prio_aging_expire` | 10000 ms | A lower priority class waits at most this long, approximately |

### kyber

| Tunable | Default | Effect |
|---|---|---|
| `read_lat_nsec` | 2000000 | Target latency of reads. Lower: writes lose tokens earlier |
| `write_lat_nsec` | 10000000 | Target latency of writes |

### bfq

| Tunable | Default | Effect |
|---|---|---|
| `low_latency` | 1 | Weight raising for interactive and soft real-time processes. 0: exact shares |
| `slice_idle` | 8 ms | Wait for the next request of a synchronous process. 0: more throughput on flash and RAID, weaker guarantees |
| `slice_idle_us` | 8000 µs | The same value in microseconds |
| `timeout_sync` | 125 ms, rounded to jiffies | Longest service of one queue; also sizes the automatic budget |
| `max_budget` | 0: automatic | Largest budget in sectors |
| `strict_guarantees` | 0 | 1: one request in the device at a time, and always idle. Exact and slow |
| `fifo_expire_sync` | 125 ms, rounded | Age rescue inside a queue, synchronous |
| `fifo_expire_async` | 250 ms, rounded | The same, asynchronous |
| `back_seek_max` | 16384 KiB | Longest backward seek that counts as near |
| `back_seek_penalty` | 2 | Cost of a backward distance against a forward one |

The weight of a cgroup is not here: use `io.bfq.weight` (1 to 1000, default 100) in the cgroup directory. `io.weight` belongs to the io.cost controller.

## E.10 Where to look when a write fails

| Error | Usual cause |
|---|---|
| `EINVAL` on `scheduler` | Not built in, and no module `NAME-iosched` |
| `EINVAL` on `async_depth` | No scheduler is active, or the value is 0 |
| `EINVAL` on `nr_requests` | `none` is active and the value is above the driver's depth |
| `EINVAL` on `max_sectors_kb` | Smaller than 4. A value above `max_hw_sectors_kb` is accepted and reduced |
| `EINVAL` on `wbt_lat_usec` | No `CONFIG_BLK_WBT`, or a value below −1 |
| `EBUSY` | A scheduler switch or a queue update is running: try again |
| `ENOENT` | The attribute is hidden: not a blk-mq device, not zoned, or no timeout handler |
