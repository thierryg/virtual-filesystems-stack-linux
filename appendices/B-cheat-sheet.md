# B. Cheat sheet: commands, /proc, and /sys

For Linux 7.4. `DEV` is a disk such as `vda` or `nvme0n1`, `MNT` a mount point, `PID` a process. Most commands need root. The lab VM has all these tools except `lsof` and `perf`. Queue attributes are in [Appendix E](E-queue-sysfs.md), mount options in [Appendix D](D-mount-options.md), tracepoints in [Appendix F](F-tracing.md).

## B.1 First five minutes on an unknown system

```sh
uname -r; cat /proc/cmdline                         # kernel and boot parameters
findmnt -o TARGET,SOURCE,FSTYPE,OPTIONS             # mount tree with the effective options
lsblk -o NAME,TYPE,SIZE,FSTYPE,MOUNTPOINTS,SCHED,ROTA,DISC-GRAN
df -hT; df -i                                       # space, and inodes
grep -E 'Dirty|Writeback:|^Cached|MemAvail' /proc/meminfo
cat /proc/pressure/io                               # is somebody waiting for I/O?
iostat -x 1 5                                       # which disk, how long
dmesg --level=err,warn | tail -30                   # what the kernel complains about
```

## B.2 Find the answer

| Question | Command |
|---|---|
| Which filesystem holds this file? | `findmnt -T FILE`; `stat -f FILE` |
| Which types does the kernel know now? | `cat /proc/filesystems` |
| Which modules can add a type? | `find /lib/modules/$(uname -r)/kernel/fs -name '*.ko*'` |
| What does a mount hide? | `mount --bind / /mnt/x`, then look under `/mnt/x` |
| Mount is busy: who uses it? | `fuser -vm MNT`; `lsof +f -- MNT` |
| Deleted files that still use space | `lsof +L1` |
| Where are the blocks of a file? | `filefrag -v FILE` |
| Is the file in the page cache? | `fincore FILE` |
| Drop the cache (tests only) | `sync; echo 3 > /proc/sys/vm/drop_caches` |
| Drop the cache of one file | `dd if=FILE iflag=nocache count=0` |
| Which system calls are slow? | `strace -f -T -e trace=%file,%desc -p PID` |
| How much I/O does a process do? | `cat /proc/PID/io`; `pidstat -d 1` |
| Why is the task blocked? | `cat /proc/PID/stack`; `echo w > /proc/sysrq-trigger; dmesg` |
| Is discard supported? | `lsblk -D`; `fstrim -v MNT` |
| Alignment for direct I/O | `cat /sys/block/DEV/queue/logical_block_size`; `statx()` with `STATX_DIOALIGN` |
| Is the volatile write cache on? | `cat /sys/block/DEV/queue/write_cache` |

## B.3 Create, check, and change

| Type | Create | Check | Information | Resize |
|---|---|---|---|---|
| ext4 | `mkfs.ext4 DEV` | `e2fsck -f DEV` | `dumpe2fs -h DEV` | `resize2fs` |
| XFS | `mkfs.xfs DEV` | `xfs_repair -n DEV` | `xfs_info MNT` | `xfs_growfs MNT` |
| btrfs | `mkfs.btrfs DEV` | `btrfs check DEV`, `btrfs scrub start MNT` | `btrfs filesystem usage MNT` | `btrfs filesystem resize` |
| F2FS | `mkfs.f2fs DEV` | `fsck.f2fs DEV` | `dump.f2fs DEV` | `resize.f2fs` |
| EROFS | `mkfs.erofs IMG DIR` | `fsck.erofs IMG` | `dump.erofs IMG` | New image |
| SquashFS | `mksquashfs DIR IMG` | None | `unsquashfs -s IMG` | New image |
| FAT | `mkfs.vfat DEV` | `fsck.vfat -n DEV` | `fsck.vfat -v -n DEV` | None |
| UBIFS | `mkfs.ubifs -r DIR …` | None, checked at mount | `ubinfo -a` | `ubirsvol` |

Never run a repair tool on a mounted filesystem.

## B.4 Mount

| Task | Command |
|---|---|
| Read-only, without journal replay (ext4) | `mount -o ro,noload DEV MNT` |
| Change options | `mount -o remount,ro MNT` |
| Bind, recursive, read-only | `mount --rbind A B`; `mount -o remount,bind,ro B` |
| Propagation | `mount --make-private MNT`, `--make-rshared`, `--make-slave` |
| Overlay | `mount -t overlay ov -o lowerdir=L,upperdir=U,workdir=W MNT` |
| Private mount namespace | `unshare -m`; enter one: `nsenter -t PID -m` |
| Detach now, clean up later | `umount -l MNT` |
| Lost NFS server | `umount -f MNT`, then `umount -l MNT` |
| Test an fstab without a reboot | `findmnt --verify`; `mount -fav` |
| Integrity of an image | `veritysetup format IMG HASH`; `veritysetup open IMG name HASH ROOT` |
| Freeze and thaw | `fsfreeze -f MNT`; `fsfreeze -u MNT` |
| NFS | `mount -t nfs -o vers=4.2 host:/export MNT`; `nfsstat -m`; `exportfs -v` |
| SMB | `mount -t cifs //host/share MNT -o credentials=FILE` |
| FUSE | `fusermount3 -u MNT`; abort: `echo 1 > /sys/fs/fuse/connections/N/abort` |

## B.5 Per process: /proc/PID

| File | Content |
|---|---|
| `mounts`, `mountinfo`, `mountstats` | Mounts in the namespace of the process: options, tree and propagation, NFS counters |
| `fd/`, `fdinfo/N` | Open files; position, flags, mount ID, inode number |
| `io` | `rchar`, `wchar`: system calls. `read_bytes`, `write_bytes`: storage |
| `stack`, `wchan`, `syscall` | Where the task waits in the kernel |
| `status` | State, and voluntary context switches |
| `ns/mnt` | Identity of the mount namespace |
| `root`, `cwd` | Root and current directory, also from another namespace |

## B.6 System: /proc

| File | Content |
|---|---|
| `/proc/filesystems` | Registered types; `nodev` means no block device |
| `/proc/diskstats` | I/O counters per device, base of `iostat` |
| `/proc/meminfo` | `Dirty`, `Writeback`, `Cached`, `SReclaimable`, `KReclaimable` |
| `/proc/vmstat` | `nr_dirty`, `nr_dirtied`, `nr_written`, `pgpgin`, `pgmajfault`, `workingset_*` |
| `/proc/slabinfo` | `dentry`, `inode_cache`, `ext4_inode_cache`, … |
| `/proc/locks` | File locks and leases |
| `/proc/pressure/io` | Share of time in which tasks wait for I/O (PSI) |
| `/proc/partitions`, `/proc/devices` | Disks with their size; major numbers |
| `/proc/fs/ext4/DEV/`, `/proc/fs/jbd2/DEV-8/info` | Options with defaults; mean time of a commit |
| `/proc/sysrq-trigger` | `w` blocked tasks, `d` locks, `s` sync, `u` read-only, `j` thaw |

## B.7 Settings: /proc/sys

| File | Default | Effect |
|---|---|---|
| `vm/dirty_background_ratio`, `_bytes` | 10% | The flusher starts |
| `vm/dirty_ratio`, `_bytes` | 20% | Writers are throttled |
| `vm/dirty_expire_centisecs` | 3000 | Age at which dirty data is written |
| `vm/dirty_writeback_centisecs` | 500 | Period of the flusher |
| `vm/vfs_cache_pressure` | 100 | Reclaim of dentries and inodes against page cache |
| `vm/drop_caches` | | Write 1: page cache, 2: dentries and inodes, 3: both |
| `fs/file-max`, `fs/file-nr` | From RAM | Open files in the system: limit, and use |
| `fs/nr_open` | 1048576 | Upper limit for `RLIMIT_NOFILE` |
| `fs/dentry-state`, `fs/inode-nr` | | Number of dentries (with negative ones) and inodes |
| `fs/mount-max` | 100000 | Mounts in one namespace |
| `fs/pipe-max-size` | 1048576 | Largest pipe for a user without privileges |
| `fs/aio-max-nr` | 65536 | Requests of all AIO contexts |
| `fs/inotify/max_user_watches` | From RAM | Watches of one user |
| `fs/protected_symlinks`, `fs/protected_hardlinks` | 0 in the kernel | Protection in shared directories such as `/tmp` |
| `kernel/hung_task_timeout_secs` | 120 | Report of tasks blocked for longer |

## B.8 Devices and filesystems: /sys

| Path | Content |
|---|---|
| `/sys/block/DEV/queue/` | Scheduler, depth, limits, cache: Appendix E |
| `/sys/block/DEV/stat`, `inflight` | Counters; requests in the driver now (reads, writes) |
| `/sys/block/DEV/holders`, `slaves` | Stack of dm, LVM, and MD |
| `/sys/block/DEV/make-it-fail` | Fault injection, debug kernel |
| `/sys/class/bdi/MAJ:MIN/` | `read_ahead_kb`, `max_ratio`, `strict_limit` |
| `/sys/fs/ext4/DEV/` | `errors_count`, `lifetime_write_kbytes`, `mb_*` |
| `/sys/fs/xfs`, `/sys/fs/btrfs`, `/sys/fs/f2fs`, `/sys/fs/erofs` | The same idea for other types |
| `/sys/fs/fuse/connections/N/` | `waiting`, `abort`, `max_background`, `congestion_threshold` |
| `/sys/fs/cgroup/GROUP/` | `io.stat`, `io.max`, `io.weight`, `io.latency`, `io.pressure` |
| `/sys/kernel/debug/block/DEV/` | State of blk-mq: tags, hardware queues, requests |
| `/sys/kernel/debug/bdi/MAJ:MIN/stats` | Writeback state of one device |
| `/sys/kernel/tracing/` | ftrace |
| `/sys/kernel/debug/kmemleak`, `failslab/`, `fail_make_request/` | Debug kernel |

## B.9 Measure

```sh
fio --name=r --filename=FILE --size=1G --rw=randread --bs=4k --iodepth=32 \
    --ioengine=io_uring --direct=1 --runtime=30 --time_based --group_reporting
blktrace -d /dev/DEV -o - | blkparse -i -              # each request, live
trace-cmd record -e block -e jbd2 COMMAND; trace-cmd report
bpftrace src/11-tracing/block-latency.bt               # device or queue?
perf trace -s COMMAND                                  # time in each system call
```

Before you believe a number: state the cache (cold or warm), the queue depth, the size of the data against the RAM, and run it three times. See Module 15.
