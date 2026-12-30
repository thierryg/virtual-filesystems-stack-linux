# The Linux VFS: Kernel Internals, Filesystems, Block Drivers, and FUSE

An advanced technical presentation and hands-on training for embedded Linux engineers.

> **Status:** complete, first edition. The deliverable is one PDF, `book/linux-vfs.pdf`: the slides, then the handbook with the notes, labs, and appendices. This README is the detailed plan; section 13 says what was delivered and what was not tested. Kernel facts are checked against the Linux 7.4 source tree (released on December 20, 2026). Open points are listed in the verification register.

## Contents

- [1. Scope and audience](#1-scope-and-audience)
- [2. Version baseline](#2-version-baseline)
- [3. Course overview](#3-course-overview)
- [4. Detailed module plan](#4-detailed-module-plan)
- [5. Code examples](#5-code-examples)
- [6. Labs](#6-labs)
- [7. Performance measurement protocol](#7-performance-measurement-protocol)
- [8. Diagrams and illustrations](#8-diagrams-and-illustrations)
- [9. Repository layout](#9-repository-layout)
- [10. Markdown to PDF converter](#10-markdown-to-pdf-converter)
- [11. Writing conventions](#11-writing-conventions)
- [12. Verification register](#12-verification-register)
- [13. Delivered state](#13-delivered-state)
- [14. Appendices](#14-appendices)
- [15. Primary references](#15-primary-references)

## 1. Scope and audience

The course follows one I/O from the system call to the device and back. It then uses that knowledge to mount, tune, measure, and write filesystems.

| Question | Where it is answered |
|---|---|
| What does the VFS do, and which objects does it manage? | Modules 01–04 |
| How do the VFS, a filesystem, and a block driver cooperate? | Modules 05–07 |
| Which filesystems exist, how do they work, and how do they compare? | Module 06, Appendix I |
| What happens when a local or remote filesystem is mounted? | Modules 08–10 |
| What do `/proc/filesystems` and `/proc/mounts` really show? | Modules 11–12 |
| Which I/O optimizations exist, and what do they cost? | Module 13 |
| How do the I/O schedulers work, and which one should be used? | Module 14 |
| How is storage performance measured correctly? | Module 15 |
| How is a filesystem written with libfuse, then ported to the kernel? | Modules 16–18 |

**Audience.** Embedded Linux, BSP, kernel, and storage engineers.

**Prerequisites.** C, Linux system programming, basic kernel module development, and the command line.

**Learning outcomes.** At the end of the course, participants can:

- trace a `read()` or `write()` through every layer, and name the function that owns each step;
- explain the lifetime and locking of superblocks, inodes, dentries, and files;
- debug a failed or unexpected mount, including namespaces and propagation;
- choose a filesystem, mount options, and an I/O scheduler from measurements;
- write a filesystem with the high-level and low-level libfuse APIs;
- port that filesystem to a kernel module and prove that both versions behave the same way.

**Out of scope.** Cluster filesystems in depth (GFS2, OCFS2), MD RAID internals, and SCSI or NVMe protocol details. They appear only where they explain a VFS or block layer behavior.

## 2. Version baseline

| Component | Version | Role |
|---|---|---|
| Linux | 7.4 | Reference for every code walk and kernel module |
| Linux | 7.3 | 2026 LTS |
| Linux | 6.18, 6.12, 6.6, 6.1 | Compatibility notes for LTS-based products |
| libfuse | 3.18.3 | High-level and low-level APIs |
| Python | 3.10 or later | Converter, consistency checker, and test tools |

VFS interfaces change often. Each code walk names the kernel version, and Module 18 includes a porting table based on the following differences between release headers:

| Interface | Older form | Current form in 7.4 |
|---|---|---|
| Mount entry point | `file_system_type.mount`, still in 6.18 | Removed in 7.0; `init_fs_context` only |
| First argument of create, mkdir, … | `struct user_namespace *` in 6.1; `struct mnt_idmap *` in 6.6 to 7.3 | `const struct mnt_idmap *` (7.4) |
| `inode_operations.create` | Has a bool excl argument in 7.2 | Argument removed in 7.3 |
| `inode_operations.mkdir` | Returns int in 6.12 | Returns `struct dentry *` (6.18 and later) |
| `write_begin` / `write_end` | Take a `struct file *` in 6.12 | Take a `const struct kiocb *` (6.18 and later) |
| `address_space_operations.writepage` | Present in 6.12 | Removed; writepages only |
| File mapping hook | mmap | `mmap_prepare` added (6.18 and later); mmap still exists |
| iomap iteration | `struct iomap_ops` with an `iomap_begin` / `iomap_end` pair | Single `iomap_next` callback: optional beside the pair in 7.3, the only form in 7.4, where `struct iomap_ops` is gone |

## 3. Course overview

The full course lasts five days of 6.5 hours: 1950 minutes and about 430 slides. Durations include the labs. Module 06 has 14 slides for the classroom and 30 reference slides for self-study.

| Day | Module | Duration | Slides |
|---|---|---|---|
| 1 | 01 — Introduction and architecture | 60 min | 14 |
| 1 | 02 — VFS objects | 90 min | 20 |
| 1 | 03 — Path lookup and the dentry cache | 105 min | 18 |
| 1 | 04 — File I/O, page cache, and writeback | 135 min | 28 |
| 2 | 05 — The contract between the VFS and a filesystem | 90 min | 20 |
| 2 | 06 — Filesystems in detail and compared | 60 min | 44 |
| 2 | 07 — Block layer and block drivers | 150 min | 30 |
| 2 | 08 — Mount internals | 90 min | 20 |
| 3 | 09 — Mounting local filesystems | 75 min | 18 |
| 3 | 10 — Mounting remote filesystems | 90 min | 20 |
| 3 | 11 — `/proc/filesystems` | 30 min | 8 |
| 3 | 12 — `/proc/mounts`, mountinfo, mountstats, and `statmount()` | 60 min | 14 |
| 3 | 13 — I/O optimization, layer by layer | 135 min | 30 |
| 4 | 14 — I/O schedulers | 135 min | 30 |
| 4 | 15 — Measuring storage performance | 135 min | 24 |
| 4 | 16 — FUSE and libfuse architecture | 120 min | 24 |
| 5 | 17 — libfuse examples | 120 min | 20 |
| 5 | 18 — Porting a FUSE filesystem to the kernel | 180 min | 32 |
| 5 | 19 — Debugging, testing, and security | 45 min | 12 |
| 5 | 20 — Capstone review | 45 min | 4 |

### Shorter tracks

| Track | Duration | Modules |
|---|---|---|
| Conference talk | 60 min | Condensed 01, 04, 07, 14, 18 |
| VFS and mounts | 2 days | 01–04, 08–12 |
| Storage performance | 2 days | 04, 07, 13–15 |
| Filesystem development | 3 days | 02–05, 07, 16–19 |

## 4. Detailed module plan

Every module uses the same order: goal, concepts, kernel code walk, commands, lab, key takeaways, and quiz. Diagram types are O (object), S (sequence), T (state), F (flow or architecture), I (illustration), and C (chart).

### Part I — VFS foundations

#### Module 01 — Introduction and architecture

**Goal.** Place the VFS in the kernel and define the vocabulary of the course.

- The problem that the VFS solves: one API for disk, flash, network, and pseudo filesystems
- "Everything is a file" and its limits: sockets, `ioctl()`, anonymous inodes
- The layers: system calls, VFS, page cache, filesystem, block layer, driver, device
- Paths that skip layers: pseudo filesystems, network filesystems, DAX, direct I/O, raw flash (MTD/UBI)
- The VFS as an object model in C: structures, operation tables, `container_of()`
- Source map: `fs/`, `mm/filemap.c`, `mm/page-writeback.c`, `block/`, `drivers/block/`, `include/linux/fs.h`
- Test environment: QEMU, User Mode Linux, ftrace, bpftrace, and debugfs

**Diagrams.** D01-1 (F) full storage stack · D01-2 (F) paths that skip layers · D01-3 (I) one read() crossing the layers

**Lab.** Lab 01

#### Module 02 — VFS objects

**Goal.** Master the main objects, their operation tables, and their lifetimes.

- `struct file_system_type`: the driver registration object and its FS_* flags
- `struct super_block`: one mounted filesystem instance, `s_op`, `s_bdi`, `s_root`, `s_active`, `s_umount`
- `struct inode`: identity and metadata, `i_op`, `i_fop`, `i_mapping`, `i_rwsem`, private data embedding
- `struct dentry`: a name in a directory; positive, negative, and in-lookup dentries
- `struct file`: an open file description, `f_pos`, `f_mode`, `f_mapping`, and its reference count
- `struct address_space`: the page cache of one object, its XArray, and folios
- `struct mount`, `struct vfsmount`, and `struct path`
- Per-process view: `files_struct`, descriptor table, `fs_struct`, nsproxy
- Shared state after `dup()`, `fork()`, a second `open()`, and a hard link
- Lifetimes: `iget_locked()`, `iput()`, `evict_inode`, `dput()`, `fput()`, `deactivate_super()`
- Deleted but still open files; `O_TMPFILE`
- LRU lists, shrinkers, and `vfs_cache_pressure`

**Diagrams.** D02-1 (O) object model with cardinalities · D02-2 (O) operation tables · D02-3 (O) descriptor sharing after dup() and fork() · D02-4 (T) inode life cycle · D02-5 (T) dentry states

**Lab.** Lab 02

#### Module 03 — Path lookup and the dentry cache

**Goal.** Explain how a path becomes a file, without locks in the common case.

- `openat2()` step by step: `do_file_open()` (`do_filp_open()` in older kernels), `path_openat()`, `link_path_walk()`, `vfs_open()`
- The dentry hash table, `d_seq`, lockref, and RCU
- RCU-walk and ref-walk; when and why a walk restarts with `-ECHILD`, then with `LOOKUP_REVAL`
- Slow path: parallel lookups, `i_op->lookup()`, `d_splice_alias()`
- Negative dentries: benefits and memory cost
- Mount point crossing, .., symbolic links, and the 40-link limit
- Permission checks: DAC, POSIX ACLs, capabilities, LSM hooks, idmapped mounts
- `d_revalidate` and network filesystems
- Directory locking for `create()`, `unlink()`, and `rename()`
- Safe resolution: `O_PATH`, `RESOLVE_BENEATH`, `RESOLVE_IN_ROOT`, and time-of-check races

**Diagrams.** D03-1 (S) openat() with a cold and a warm cache · D03-2 (F) RCU-walk to ref-walk fallback · D03-3 (I) path walk across two mounts

**Lab.** Lab 03

#### Module 04 — File I/O, page cache, and writeback

**Goal.** Follow data between user memory, the page cache, and the filesystem.

- `vfs_read()` and `vfs_write()`: checks, `struct kiocb`, `struct iov_iter`
- Buffered read: `filemap_read()`, cache hit, cache miss, readahead, folio lock
- Buffered write: `write_begin`, copy, `write_end`, dirty folios; the iomap variant
- Writeback: `bdi_writeback`, flusher workers, writepages, `balance_dirty_pages()`
- Dirty thresholds: `dirty_background_ratio`, `dirty_ratio`, `dirty_expire_centisecs`, `dirty_writeback_centisecs`
- Direct I/O: alignment, `statx()` with `STATX_DIOALIGN`, cache coherence, fallback to buffered I/O
- `mmap()`: page faults, `page_mkwrite`, `MAP_SHARED` and `MAP_PRIVATE`
- Durability: `fsync()`, `fdatasync()`, `sync_file_range()`, `O_SYNC`, `O_DSYNC`, `syncfs()`
- The durable replace pattern: write, `fsync()`, `rename()`, `fsync()` on the directory
- Writeback errors: `errseq_t`, and why an error is reported once per descriptor
- `splice()`, `sendfile()`, `copy_file_range()`, and reflinks
- Asynchronous I/O: `io_uring`, `IOCB_NOWAIT`, worker threads, polling
- File locks, leases, and file notification (inotify, fanotify)

**Diagrams.** D04-1 (S) buffered read, hit and miss · D04-2 (S) buffered write and later writeback · D04-3 (S) fsync() down to the device flush · D04-4 (T) folio states · D04-5 (F) buffered, direct, mmap, and io_uring paths compared · D04-6 (I) readahead window growth

**Lab.** Lab 04

### Part II — Filesystems and block drivers

#### Module 05 — The contract between the VFS and a filesystem

**Goal.** Know what a filesystem must provide, and what it can take from the kernel libraries.

- Registration: `register_filesystem()`, module aliases, and fs-`<name>` autoloading
- `fs_context`: parameter parsing, `get_tree`, `fill_super`, reconfigure
- Choosing the superblock helper: `get_tree_bdev()`, `get_tree_nodev()`, `get_tree_single()`, `get_tree_keyed()`
- `super_operations`: allocation, `write_inode`, `evict_inode`, `sync_fs`, `freeze_fs`, statfs, `show_options`
- `inode_operations`, `file_operations`, `address_space_operations`, `dentry_operations`: required, optional, and default methods
- Generic building blocks: libfs, simple_*, generic_file_*, mpage, `seq_file`
- Mapping file offsets to blocks: `buffer_head` with `get_block`, then iomap
- Locking rules: which locks the VFS holds for each method, and lock ordering
- Reclaim context: `memalloc_nofs_save()` and filesystem recursion
- Freeze, thaw, and shutdown
- Export support for NFS: `export_operations` and file handles

**Diagrams.** D05-1 (O) operation tables and their providers · D05-2 (S) create() from the VFS to a disk filesystem · D05-3 (F) buffer_head and iomap compared

**Lab.** Lab 05

#### Module 06 — Filesystems in detail and compared

**Goal.** Describe every filesystem family of Linux 7.4 in detail, compare the designs on the same criteria, and select one from facts.

Each filesystem uses the same sheet: purpose, on-disk or in-memory structure, allocation, crash consistency, integrity, limits, key mount options, tools, strengths, weaknesses, and embedded usage.

- Classification: block, raw flash, read-only image, memory, pseudo, stacked, network, and cluster
- ext2, ext3, and ext4: block groups, extents, delayed allocation, jbd2, fast commit
- XFS: allocation groups, B+ trees, delayed logging, reflink, realtime device
- Btrfs: tree forest, checksums, snapshots, send and receive, RAID profiles, compression
- F2FS: segments, node address table, checkpoints, garbage collection, zoned devices
- Raw flash: MTD, UBI, UBIFS, and JFFS2; wear leveling and bad blocks
- Read-only images: SquashFS, EROFS, cramfs, romfs; compression and random access cost
- Exchange formats: FAT, exFAT, NTFS, UDF, ISO 9660, HFS+
- Specialized block filesystems: NILFS2, JFS, zonefs, minix, and legacy formats
- Memory filesystems: tmpfs, ramfs, hugetlbfs
- Pseudo filesystems: procfs, sysfs, debugfs, tracefs, configfs, cgroup2, devtmpfs, devpts, bpffs, securityfs, efivarfs, pstore
- Stacked filesystems: overlayfs (copy-up, whiteouts, redirects) and eCryptfs
- Network and shared filesystems: NFS, SMB, Ceph, AFS, 9p, virtiofs; cluster filesystems GFS2 and OCFS2
- Outside the kernel tree: OpenZFS and FUSE-based filesystems
- Crash consistency compared: journal, log-structured, copy-on-write, and what applications still must do
- Integrity and encryption: fs-verity, fscrypt, dm-verity, dm-crypt
- Comparison matrices: features, limits, consistency, integrity, flash behavior, memory use, tools, and maintenance state
- Measured comparison: image size, mount time, read and write results from Lab 06
- Selection guide for embedded products: medium, wear, power loss, boot time, image size, update method

**Diagrams.** D06-1 (F) filesystem taxonomy · D06-2 (S) ext4 ordered-mode transaction · D06-3 (I) overlayfs layers and copy-up · D06-4 (F) selection decision tree · D06-5 (I) ext4 on-disk layout · D06-6 (I) Btrfs tree forest and copy-on-write · D06-7 (I) F2FS on-disk areas · D06-8 (I) UBI and UBIFS on raw flash · D06-9 (I) SquashFS and EROFS layouts compared

**Lab.** Lab 06

#### Module 07 — Block layer and block drivers

**Goal.** Explain how filesystem I/O becomes hardware commands, and write a small driver.

- `struct gendisk`, `struct block_device`, `struct request_queue`, `struct queue_limits`
- `struct bio`: segments, sectors, operations, flags, completion callback
- How filesystems build bios: `bh_submit()`, mpage, iomap, direct I/O
- `submit_bio()`: checks, cgroup throttling, splitting, stacked devices, `blk_mq_submit_bio()`
- From bio to `struct request`: merging, plugging, and tags
- blk-mq: software queues, hardware queues, CPU mapping, `struct blk_mq_tag_set`
- The dispatch path with and without a scheduler
- The driver contract, `struct blk_mq_ops`: `queue_rq`, `commit_rqs`, `queue_rqs`, timeout, poll, complete
- DMA mapping, scatter-gather lists, interrupt and polled completion
- Completion: `blk_mq_end_request()`, `bio_endio()`, folio unlock, task wakeup
- Flush and FUA; volatile write caches; what `fsync()` needs from the driver
- Discard, write zeroes, zoned devices, atomic writes
- Error handling: `blk_status_t`, retries, timeouts
- Stacked drivers: device mapper, MD, loop; user-space block devices with ublk
- The block device as a file: the bdev pseudo filesystem and exclusive claims by mounted filesystems
- Real drivers in brief: NVMe, virtio-blk, SCSI, eMMC/SD
- Code walk: ramblk, a minimal blk-mq RAM disk

**Diagrams.** D07-1 (O) block layer objects · D07-2 (S) folio to bio to request to driver and back · D07-3 (F) blk-mq queue mapping · D07-4 (T) request states · D07-5 (S) flush and FUA sequence · D07-6 (F) stacked devices: dm-crypt on LVM on NVMe

**Lab.** Lab 07

### Part III — Mounting local and remote filesystems

#### Module 08 — Mount internals

**Goal.** Understand mounts as kernel objects, separate from filesystems.

- A superblock, a mount, and a mount point are three different things
- The mount tree, `struct mount`, mount namespaces, and the mount hash
- Legacy path: `mount(2)`, `path_mount()`, `do_new_mount()`, `vfs_get_tree()`, `do_add_mount()`
- File-descriptor API: `fsopen()`, `fsconfig()`, `fsmount()`, `move_mount()`, `open_tree()`, `fspick()`, `mount_setattr()`
- Reading driver error messages from the filesystem context
- Superblock options and per-mount attributes; the special case of ro
- New superblock or reuse: `sget_dev()`, `sget_fc()`, and `FSCONFIG_CMD_CREATE_EXCL`
- Bind, move, and recursive mounts; `MOVE_MOUNT_BENEATH`
- Propagation: shared, private, slave, unbindable, peer groups
- Namespaces, `pivot_root()`, idmapped mounts, unprivileged mounts, `FS_USERNS_MOUNT`
- Unmount: `-EBUSY`, `MNT_DETACH`, `MNT_FORCE`, `MNT_EXPIRE`, and finding who holds the mount
- Security: LSM hooks, `nosuid`, `nodev`, `noexec`, `nosymfollow`, locked mounts

**Diagrams.** D08-1 (O) mount, superblock, dentry, and namespace · D08-2 (S) mount(2) · D08-3 (S) file-descriptor mount API · D08-4 (I) mount propagation between namespaces · D08-5 (T) mount life cycle

**Lab.** Lab 08

#### Module 09 — Mounting local filesystems

**Goal.** Mount every common type of local filesystem, from the shell to the kernel.

- `mount(8)` and libmount: detection by blkid, `/etc/fstab`, helpers, `/run/mount/utab`
- Block device mount walk: `get_tree_bdev_flags()`, `lookup_bdev()`, `sget_dev()`, `setup_bdev_super()`, `fill_super()`, journal recovery
- Image files: loop devices, `LOOP_CONFIGURE`, direct I/O mode
- Device mapper stacks: LVM, dm-crypt, dm-verity
- Raw flash: MTD partitions, UBI attach, UBIFS volumes
- Memory: tmpfs size, inodes, huge pages, and zram as a block device
- overlayfs for read-only root filesystems with a writable layer
- Root filesystem at boot: root=, rootfstype=, rootwait, initramfs, `switch_root`
- systemd mount and automount units, dependencies, nofail, x-systemd.device-timeout
- Mount options by filesystem: safety, performance, and flash wear
- Remount, online resize, freeze, and snapshot
- Failure cases: unknown type, bad superblock, wrong options, read-only fallback after an error

**Diagrams.** D09-1 (S) mounting ext4 from a block device · D09-2 (S) boot: initramfs to final root · D09-3 (F) secure embedded root: EROFS, dm-verity, overlayfs

**Lab.** Lab 09

#### Module 10 — Mounting remote filesystems

**Goal.** Explain what changes when the storage is on the other side of a network.

- What a network filesystem replaces: no block device, a server connection, attributes that can become stale
- NFS: versions 3, 4.0, 4.1, 4.2; `mount.nfs`; client objects; RPC; sessions
- NFS options: hard, soft, timeo, retrans, rsize, wsize, nconnect, actimeo, lookupcache
- NFS consistency: close-to-open, delegations, silly rename, ESTALE, locking
- pNFS and copy offload
- SMB: `mount.cifs`, dialects, leases, multichannel, signing, encryption, POSIX extensions
- Virtualization: 9p and virtiofs, shared page cache and DAX
- Ceph and AFS overview; SSHFS as a FUSE case
- Shared kernel code: the netfs library and FS-Cache with cachefiles
- Remote block devices compared: iSCSI, NVMe over Fabrics, NBD. One initiator, a local filesystem, and different risks
- Automounting: autofs, submounts, `d_automount`, systemd automount
- Network root filesystem for development boards: root=`/dev/nfs`, TFTP, ip=
- Security: `AUTH_SYS` limits, Kerberos (krb5, krb5i, krb5p), NFS over TLS, SMB encryption, root squash
- Failure modes: server loss, tasks in uninterruptible sleep, lazy unmount, boot ordering with _netdev

**Diagrams.** D10-1 (S) NFSv4 mount · D10-2 (S) close-to-open between two clients · D10-3 (F) network filesystem and network block device compared · D10-4 (T) NFS client when the server stops

**Lab.** Lab 10

#### Module 11 — /proc/filesystems

**Goal.** Read this file correctly, and know what it does not say.

- Content: the filesystem types registered in the running kernel
- Format: optional `nodev`, a tab, then the name
- `nodev` means that `FS_REQUIRES_DEV` is not set; it does not mean "virtual" (NFS, FUSE, and overlayfs are `nodev`)
- Code walk of `fs/filesystems.c`: registration, the RCU list, and the string cached for readers (both since 7.2; a list under a reader-writer lock before)
- Modules: a type that is missing can still be mountable, through `request_module`("fs-%.*s")
- fuse, fuseblk, and fusectl entries
- Users of the file: `mount(8)` without -t, libblkid, libselinux
- Related sources: `/lib/modules/*/modules.builtin`, modules.alias, `/etc/filesystems`, zcat `/proc/config.gz`
- Attack surface: disabling unused filesystem modules on a product

**Diagrams.** D11-1 (S) mount -t xfs with module autoloading · D11-2 (I) annotated /proc/filesystems

**Lab.** Lab 11

#### Module 12 — /proc/mounts, mountinfo, mountstats, and statmount()

**Goal.** Inspect mounts reliably, by hand and from a program.

- `/proc/mounts` is a symbolic link to self/mounts: every process sees its own namespace
- The six fields, their origin in `show_vfsmnt()`, and why the last two are always 0 0
- Superblock options, per-mount options, and options printed by the filesystem through `show_options`
- Escaping of spaces, tabs, newlines, and backslashes (\040, \011, \012, \134), plus # (\043) in the source field
- The type.subtype form, as in fuse.sshfs
- `/proc/<pid>/mountinfo`: mount ID, parent ID, device, root, propagation tags, and the - separator
- `/proc/<pid>/mountstats`: NFS per-operation statistics; also cifs, XFS, and Btrfs statistics
- `/etc/mtab`, `/run/mount/utab`, and findmnt
- Watching for changes: `poll()` with POLLERR and POLLPRI, and fanotify mount events
- Limits of text files: races, cost with thousands of mounts, hidden and overmounted entries
- `listmount()` and `statmount()` (Linux 6.8 and later), unique mount IDs, `STATX_MNT_ID_UNIQUE`
- Comparison table: which interface to use for each need

**Diagrams.** D12-1 (I) annotated /proc/mounts line · D12-2 (I) annotated mountinfo line · D12-3 (S) reading /proc/self/mounts through seq_file

**Lab.** Lab 12

### Part IV — I/O performance

#### Module 13 — I/O optimization, layer by layer

**Goal.** Know every major tuning point, its mechanism, its cost, and how to prove its effect.

Each entry uses the same card: mechanism, setting, when it helps, when it hurts, and how to measure it.

- Method. Workload model, one change at a time, and the cost of lost durability
- Application. I/O size and alignment, `readv()/writev()`, batching, `posix_fadvise()`, `readahead()`, `fallocate()`
- System calls. `io_uring`: registered buffers and files, SQPOLL, IOPOLL; `RWF_NOWAIT`, `RWF_HIPRI`, `RWF_ATOMIC`, `RWF_DONTCACHE`
- Copies. `splice()`, `sendfile()`, `copy_file_range()`, reflink, `mmap()` trade-offs
- VFS. Dentry and inode caches, `vfs_cache_pressure`, relatime, noatime, lazytime
- Page cache. `read_ahead_kb`, large folios, dirty limits in ratio and bytes, per-device limits, `drop_caches` for tests only
- Filesystem. Delayed allocation, extents, preallocation, stripe alignment, journal modes and placement, discard and fstrim, compression
- Block layer. Plugging, merging, `nr_requests`, `async_depth`, `max_sectors_kb`, `rq_affinity`, nomerges, writeback throttling (`wbt_lat_usec`), polling
- Isolation. cgroup v2 io.max, io.latency, io.cost, io.prio.class, io.weight; cgroup writeback
- Priorities. `ioprio_set()`, ionice, and which schedulers respect them
- Device. Queue depth, NUMA and interrupt affinity, NVMe poll queues, write cache, sector format, write hints and streams
- Memory. zram, zswap, and reclaim effects on I/O
- Direct access. DAX and persistent memory
- Embedded. eMMC/SD characteristics, wear, write amplification, power loss, boot time, read-only root, f2fs and ubifs settings
- Dangerous settings. nobarrier-style options, disabled caches or flushes, eatmydata: what is lost and when
- Recipes. Database, boot, streaming, logging, containers, mixed latency-sensitive workloads

**Diagrams.** D13-1 (F) tuning points on the storage stack · D13-2 (F) optimization decision tree · D13-3 (S) io_uring with SQPOLL · D13-4 (I) plugging and merging

**Lab.** Lab 13

#### Module 14 — I/O schedulers

**Goal.** Explain each scheduler, configure it, and select it from measurements.

- Why schedule I/O: seek cost, fairness, latency, and throughput
- History: the single-queue schedulers (noop, deadline, CFQ, anticipatory) and their removal with the legacy path
- The framework: `struct elevator_type`, `struct elevator_mq_ops`, insertion, merging, dispatch, completion
- How the kernel picks a default: `mq-deadline` for one hardware queue or shared tags, none otherwise
- One sheet per scheduler: description, role, algorithm, data structures, tunables, usage, limits

| Scheduler | Role | Algorithm | Main tunables (defaults in 7.4) | Typical usage |
|---|---|---|---|---|
| none | Lowest overhead | FIFO through software queues; merging still occurs | None | NVMe, fast multi-queue devices, some virtual machines |
| `mq-deadline` | Bounded wait time | Sector-sorted trees and FIFO lists per direction and priority | `read_expire` 500 ms, `write_expire` 5 s, `writes_starved` 2, `fifo_batch` 16, `prio_aging_expire` 10 s, `front_merges` | HDD, SATA SSD, eMMC |
| kyber | Latency targets | Token pools per I/O domain, adjusted from latency histograms | `read_lat_nsec` 2 ms, `write_lat_nsec` 10 ms | Fast multi-queue devices with mixed loads |
| bfq | Fair share and responsiveness | Budgets in sectors, B-WF2Q+ service order, idling, weight raising | `slice_idle` 8 ms, `low_latency`, `timeout_sync` 125 ms, `max_budget`, `strict_guarantees` | HDD, SD, eMMC, interactive systems, proportional weights |

- Changing the scheduler: sysfs, udev rules, kernel configuration, device tree products
- Interaction with priorities, cgroups, writeback throttling, `nr_requests`, and `async_depth`
- Observing the scheduler: `/sys/kernel/debug/block/`, block tracepoints, biolatency
- Selection matrix by device and by goal
- Common errors: stacked devices, double scheduling in guests, tests with buffered writes, stale tuning guides that mention CFQ
- Extra topic: the structure of a minimal scheduler module

**Diagrams.** D14-1 (S) request life with and without a scheduler · D14-2 (I) mq-deadline trees and FIFOs · D14-3 (I) kyber token domains · D14-4 (I) BFQ budgets and service order · D14-5 (F) scheduler selection tree · D14-6 (O) elevator framework objects

**Lab.** Lab 14

#### Module 15 — Measuring storage performance

**Goal.** Produce numbers that are correct, repeatable, and useful for a decision.

- Metrics: IOPS, throughput, latency percentiles, queue depth, utilization, CPU cost per I/O
- Little's law, saturation, and why averages hide problems
- `fio` in depth: job files, engines, iodepth, direct, `ramp_time`, norandommap, percentiles, JSON output
- Reading iostat -x: await, aqu-sz, and why %util is misleading on parallel devices
- `/proc/diskstats`, `/proc/<pid>/io`, `/proc/pressure/io`, `/proc/vmstat`, cgroup io.stat
- Tracing: blktrace, blkparse, btt, ftrace, trace-cmd
- eBPF: biolatency, biosnoop, ext4slower, vfsstat, cachestat, and custom bpftrace scripts
- Finding the layer that adds latency: VFS, filesystem, scheduler, driver, or device
- Scheduler comparison campaign, using the protocol in section 7
- Test devices: `null_blk`, `scsi_debug`, dm-delay, dm-flakey
- Mistakes: warm cache, empty SSD, short run, wrong engine, thermal throttling, noisy host

**Diagrams.** D15-1 (F) observation points on the I/O path · D15-2 (C) latency percentiles by scheduler · D15-3 (C) IOPS and latency against queue depth · D15-4 (C) buffered, direct, and io_uring comparison

**Lab.** Lab 15

### Part V — FUSE: from user space to the kernel

#### Module 16 — FUSE and libfuse architecture

**Goal.** Understand the protocol, the library, and the performance model.

- Components: `fs/fuse/`, `/dev/fuse`, libfuse, fusermount3
- Protocol: `fuse_in_header`, `fuse_out_header`, opcodes, unique, nodeid
- `FUSE_INIT`: version and capability negotiation
- Request life: queueing, background limits, interrupts, abort, request timeout
- Two APIs: high-level (paths) and low-level (inodes, explicit replies)
- LOOKUP, FORGET, and reference counts; why the server must keep an unlinked inode
- Caches: `entry_timeout`, `attr_timeout`, `keep_cache`, `auto_cache`, `direct_io`, writeback cache, invalidation notifications
- Threads: single loop, multithreaded loop, cloned device descriptors
- Performance: `max_write`, `max_pages`, `splice()`, READDIRPLUS, passthrough with backing files, FUSE over `io_uring`, buffer pools and zero-copy (7.3 and later)
- Security: unprivileged mounts, `allow_other`, `default_permissions`, user namespaces, a server that stops answering
- Relatives: CUSE, virtiofs, fuseblk
- When to use FUSE, a kernel filesystem, or ublk

**Diagrams.** D16-1 (F) FUSE architecture · D16-2 (S) one read() through FUSE · D16-3 (O) libfuse API objects · D16-4 (S) LOOKUP, FORGET, and unlink of an open file · D16-5 (S) FUSE over io_uring

**Lab.** Lab 16

#### Module 17 — libfuse examples

**Goal.** Build four filesystems of increasing complexity.

- hellofs: the smallest high-level filesystem, option parsing, `fuse_main()`
- mirrorfs: a loopback filesystem with file handles, `read_buf()/write_buf()`, and per-operation statistics
- procstatfs: files generated on demand, unknown sizes, `direct_io`, and `poll()`
- tinyfs: a disk filesystem on the low-level API, prepared for the kernel port
  - On-disk format: superblock, two bitmaps, inode table, 16 extents per inode, fixed-size directory entries
  - mkfs.tinyfs, and an independent consistency checker in Python
  - Inode allocation, extent mapping, sparse files, truncate, rename, links
- Error handling, signals, daemon mode, and clean unmount
- Debugging with -d, strace, sanitizers, and `/sys/fs/fuse/connections`
- Differential testing: the same random operations on a reference filesystem and on the filesystem under test
- Case studies planned from testing:
  - shared `mmap()` returns ENODEV on a `direct_io` file unless the matching capability is enabled
  - hard links with the path-based API can create two kernel inodes, which breaks coherence with the writeback cache
- Other languages in brief: Python and Rust bindings

**Diagrams.** D17-1 (I) tinyfs disk layout · D17-2 (O) tinyfs structures · D17-3 (S) write() in mirrorfs with and without writeback cache

**Lab.** Lab 17

#### Module 18 — Porting a FUSE filesystem to the kernel

**Goal.** Move tinyfs from libfuse to a kernel module that uses the same disk image.

- Should it be ported? Performance, deployment, attack surface, maintenance, licensing
- What changes: no libc, limited stack, concurrency, page cache, memory reclaim, no process to restart
- Step 0: hellofs as a kernel module, based on libfs
- Mapping table, from FUSE operations to VFS methods:

| FUSE low-level | Kernel VFS | What the port adds |
|---|---|---|
| init | `init_fs_context`, `get_tree`, `fill_super` | Option parsing, block size, bitmaps loaded at mount |
| lookup | `inode_operations.lookup` | `iget_locked()`, `d_splice_alias()` |
| forget | `super_operations.evict_inode` | Page cache truncation before blocks are freed |
| getattr, setattr | getattr, setattr | `setattr_prepare()`, `truncate_setsize()` |
| read | `read_iter`, `read_folio`, readahead | Block mapping only; the page cache does the copy |
| write | `write_iter`, `write_begin`, `write_end`, writepages | Dirty folios and asynchronous writeback |
| create, mkdir, unlink, rename | Same names in `inode_operations` | VFS directory locks, `d_instantiate()`, link counts |
| readdir | `file_operations.iterate_shared` | `dir_emit()` and stable positions |
| `fsync` | `file_operations.fsync` | Data, metadata, then device flush |
| statfs | `super_operations.statfs` | Free counters |
| destroy | `kill_sb`, `put_super` | Clean flag and buffer release |

- Step 1: mount and read-only access
- Step 2: directories, creation, and removal
- Step 3: file data, `get_block`, writeback, and `mmap()`
- Step 4: `fsync()`, `statfs()`, remount, and `show_options`
- Step 5: locking, deadlocks, and lockdep reports explained
- Validating untrusted images: every field read from disk is checked before use
- Equivalence proof: write with FUSE, read with the kernel module, then the reverse, with a consistency check each time
- Performance comparison between the FUSE server, FUSE with caches, and the kernel module
- From `get_block` to iomap: what a modern port would change
- Porting across kernel releases, using the table in section 2
- Upstream expectations: documentation, tests, maintainership, and why some filesystems should remain in FUSE

**Diagrams.** D18-1 (F) before and after: FUSE server and kernel module · D18-2 (O) tinyfs kernel objects · D18-3 (S) write() in tinyfs from the VFS to ramblk · D18-4 (F) port steps and test gates · D18-5 (C) FUSE and kernel performance

**Lab.** Lab 18

### Part VI — Quality and wrap-up

#### Module 19 — Debugging, testing, and security

**Goal.** Make filesystem and block code reliable enough to ship.

- Debug options: KASAN, lockdep, `DEBUG_ATOMIC_SLEEP`, `DEBUG_VFS`, kmemleak
- Fault injection: failslab, `fail_make_request`, dm-flakey, dm-log-writes
- Test suites: xfstests, fsx, fsstress, kselftest, KUnit
- Power-loss testing on embedded targets
- Hung tasks: sysrq-w, `/proc/<pid>/stack`, reading a blocked I/O trace
- Crafted images, fuzzing with syzkaller, and policy for untrusted media
- CI pipeline: build matrix, sanitizers, QEMU boot, report

**Diagrams.** D19-1 (F) test pipeline · D19-2 (F) decision tree for a blocked I/O

**Lab.** Lab 19

#### Module 20 — Capstone review

**Goal.** Combine all layers in one diagnosis.

- Case: a gateway with an EROFS root, an overlay, an NFS share, and slow logging on eMMC
- Teams describe the mount tree, trace the slow path, and propose changes with measurements
- Final quiz, reading list, and next steps

**Diagrams.** D20-1 (F) capstone system architecture

**Lab.** Lab 20

## 5. Code examples

| Directory | Content | Language | Used in |
|---|---|---|---|
| `src/01-hellofs-fuse` | Smallest high-level FUSE filesystem | C | 17 |
| `src/02-mirrorfs-fuse` | Loopback filesystem with statistics and cache options | C | 13, 17 |
| `src/03-procstatfs-fuse` | Files generated on demand | C | 17 |
| `src/04-tinyfs-common` | On-disk format header, mkfs.tinyfs, consistency checker | C, Python | 17, 18 |
| `src/05-tinyfs-fuse` | tinyfs on the low-level API | C | 17, 18 |
| `src/06-hellofs-kernel` | First kernel port, based on libfs | C (module) | 05, 18 |
| `src/07-tinyfs-kernel` | Full port, one directory per step | C (module) | 18 |
| `src/08-ramblk-kernel` | Minimal blk-mq RAM disk driver | C (module) | 07, 18 |
| `src/09-mount-api` | newmount (`fsopen()` family) and lsmnt (`listmount()`, `statmount()`) | C | 08, 12 |
| `src/10-io-bench` | `fio` jobs, runner, and report generator | Shell, Python | 14, 15 |
| `src/11-tracing` | bpftrace and ftrace scripts | bpftrace, Shell | 03, 04, 07, 15 |

Rules: kernel modules build without warnings against Linux 7.4, run with KASAN and lockdep enabled, and are tested in a virtual machine or User Mode Linux, never on the development host.

## 6. Labs

| Lab | Subject | Verifiable result |
|---|---|---|
| 01 | Trace one `read()` with ftrace | Annotated call graph from system call to driver |
| 02 | Observe object lifetimes with an unlinked open file | Space is released only after the last `close()` |
| 03 | Measure path lookup with cold, warm, and negative dentries | Latency table for the three cases |
| 04 | Page cache, writeback, and `fsync()` | Dirty page graph and flush events in the trace |
| 05 | Register an empty filesystem type | New entry in `/proc/filesystems` |
| 06 | Compare ext4, F2FS, EROFS, and SquashFS images | Size, mount time, and read results |
| 07 | Build ramblk, format it, and mount ext4 on it | `fio` verify job passes on the new device |
| 08 | Mount with the file-descriptor API; test propagation | Expected mounts appear in each namespace |
| 09 | Read-only root with dm-verity and overlayfs | A modified block is rejected |
| 10 | NFS server and client in network namespaces | Close-to-open behavior and server loss are observed |
| 11 | Autoload and block a filesystem module | `/proc/filesystems` before and after |
| 12 | Write a mountinfo parser and compare it with `statmount()` | Same output for paths with spaces |
| 13 | Apply five optimizations, one at a time | Before and after table, with durability notes |
| 14 | Compare all schedulers on one device | Selection justified by p99 latency |
| 15 | Find the slow layer in a prepared system | Correct layer identified from the trace |
| 16 | Decode FUSE requests with strace | Opcode sequence for cat and ls -l |
| 17 | Complete tinyfs in user space | Differential test and consistency check pass |
| 18 | Complete the kernel port of tinyfs | The same image works with both versions |
| 19 | Find three planted bugs in a module | Reports from KASAN and lockdep explained |
| 20 | Capstone diagnosis | Written diagnosis with measurements |

Each lab directory contains `README.md`, start/, solution/, and `check.sh`.

**Lab host.** x86-64 or arm64 with KVM, 16 GB of RAM, and 60 GB of free disk space. Optional hardware: an NVMe SSD, a USB hard disk, an SD card, and a board with eMMC or raw NAND.

## 7. Performance measurement protocol

| Item | Rule |
|---|---|
| Devices | HDD, SATA SSD, NVMe SSD, eMMC or SD card, and `null_blk` for software overhead |
| Schedulers | none, `mq-deadline`, kyber, bfq |
| Workloads | 4 KiB random read, 4 KiB random write, 128 KiB sequential read and write, 70/30 mix, reader latency during a background writer, `fsync()` per write |
| Queue depths | 1, 4, 16, 32, 128 |
| Preparation | SSD preconditioning, fixed CPU frequency policy, idle system, cache dropped before buffered tests |
| Runs | 60 s after a 15 s ramp, five repetitions, median and spread reported |
| Results | IOPS, throughput, p50, p95, p99, p99.9, CPU time per I/O |
| Traceability | Kernel version, configuration, device model, firmware, `fio` version, and raw JSON kept with the charts |

Results from virtual machines are labeled as such and are never used to rank schedulers. No performance number appears in the course without its raw data.

## 8. Diagrams and illustrations

The plan contains 82 figures. Section 4 lists each one in its module.

| Type | Code | Count |
|---|---|---|
| Object | O | 10 |
| Sequence | S | 23 |
| State | T | 6 |
| Flow or architecture | F | 21 |
| Illustration | I | 18 |
| Chart | C | 4 |
| Total |  | 82 |

- Mermaid for object, sequence, state, and flow diagrams, and Graphviz for block diagrams. Sources are in `diagrams/mermaid/` and `diagrams/graphviz/`; the Markdown files reference them, and the converter renders them.
- SVG for illustrations: disk layouts, annotated files, scheduler queues.
- Python for charts, generated from the raw JSON results.
- Every figure has an ID, a caption, a text description, and a color-blind-safe palette that is readable in black and white.
- All figures are original.

## 9. Repository layout

```text
virtual-filesystems-stack-linux/
├── README.md                  # This plan
├── .gitignore                 # Ignores book/other/
├── Makefile                   # pdf, diagrams, code, test, check, clean
├── presentation/              # 01-introduction.md ... 20-capstone.md
├── appendices/                # A-glossary.md ... I-filesystems.md
├── diagrams/
│   ├── mermaid/               # Sequence and class diagrams
│   ├── graphviz/              # Object graphs and decision trees
│   ├── svg/                   # Hand-made illustrations, and the charts
│   └── charts/                # Python chart generators
├── src/                       # 01-hellofs-fuse/ ... 11-tracing/
├── docker/                    # Dockerfiles: pdf/ (converter), lab/ (kernels, QEMU, tools)
├── labs/                      # lab01/ ... lab20/
├── tests/                     # Differential tests, module tests in a VM
├── results/                   # Raw benchmark data and system descriptions
├── tools/
│   ├── md2pdf.py              # Markdown to PDF converter
│   ├── docker-pdf.sh          # Runs the converter in its Docker image
│   ├── requirements.txt
│   └── themes/                # slides.css, handout.css
└── book/                      # linux-vfs.pdf, the single generated PDF (ignored)
    └── other/                 # Local reference documents (ignored)
```

## 10. Markdown to PDF converter

`tools/md2pdf.py` is a Python 3 command-line tool. The Markdown files remain the only source.

| Function | Design |
|---|---|
| Pipeline | Markdown → HTML → PDF with WeasyPrint |
| Deliverable | One file, `book/linux-vfs.pdf`: the slides (16:9), then the handbook (A4 or Letter) with speaker notes, labs, and appendices; one outline and continuous page numbers |
| Layouts | `full` (default), `slides`, `handout` |
| Speaker notes | ::: notes blocks, removed from the slides layout |
| Scope | One module, one part, or the full book |
| Mermaid | Rendered with `mmdc` to high-resolution PNG, cached by content hash |
| Code | Pygments highlighting; line ranges included directly from `src/` |
| Navigation | Title page, table of contents with page numbers, PDF bookmarks, numbered figures |
| Checks | Broken links, missing figures, duplicate IDs, slide overflow; non-zero exit code on error |
| Network | No network access during a build |

```bash
make pdf                                               # the deliverable: book/linux-vfs.pdf
python3 tools/md2pdf.py --all -o book/linux-vfs.pdf    # the same, without Docker
python3 tools/md2pdf.py --module 14 -o book/14-io-schedulers.pdf
python3 tools/md2pdf.py --all --layout slides          # one half only, on request
python3 tools/md2pdf.py --check
```

## 11. Writing conventions

- US English, short sentences, active voice, one idea per slide.
- Kernel symbols are cited with their file path and kernel version. Line numbers are avoided.
- Code shown on a slide comes from `src/`, so it has been compiled and tested.
- Command output is captured from a real run, with the system identified.
- Callouts: Note, Warning, Embedded, and Older kernels.
- Each statement about a default value names the kernel version.

## 12. Verification register

Points that were open when the plan was written, and how each one was settled.

| ID | Point to confirm | Module | Method |
|---|---|---|---|
| V01 | Official 2026 LTS release (7.3 is expected) | All | **Closed.** 7.3 is listed as longterm, with a projected end of life in October 2028 (kernel.org, read on December 29, 2026) |
| V02 | Exact release of each interface change in section 2 | 05, 18 | **Closed.** Compared `include/linux/fs.h` and `iomap.h` of 6.1, 6.6, 6.12, 6.18, 7.0, 7.1, 7.2, 7.3, and 7.4 |
| V03 | Exact LTS floor needed for target products | 05, 18 | **Open: product decision.** The tables of module 18 cover 6.1 to 7.4 |
| V04 | Minimum libfuse version for `io_uring` transport, passthrough, and `direct_io` with `mmap()` | 16, 17 | **Closed.** Passthrough and shared `mmap()` with `direct_io`: libfuse 3.17.1 (Linux 6.9 and 6.6). io_uring: libfuse 3.18.0, 3.18.3 recommended (Linux 6.14) |
| V05 | State of FUSE buffer pools and zero-copy in 7.4 | 16 | **Closed.** In the kernel since 7.3 (protocol 7.46), run in the VM with `labs/lab16/extra/uring_zc.c`; not supported by libfuse 3.18.3 |
| V06 | NFS over TLS support in client and server tools | 10 | **Closed from source, not run.** Client option `xprtsec=`, server export option `xprtsec=` (plaintext accepted by default), tlshd needed on both sides; in nfs-utils 2.8.3 |
| V07 | SMB features enabled by default | 10 | **Closed.** Linux 7.4 client: dialects 2.1 to 3.1.1, signing and encryption not required, multichannel off. Checked in the VM against Samba 4.22 |
| V08 | none, kyber, and bfq behavior on real devices | 14, 15 | **Open.** Measured on null_blk models in the lab VM (`results/vm/`). The hardware campaign is ready in `src/10-io-bench/` and needs a dedicated disk |
| V09 | Large folio and atomic write support by filesystem | 13 | **Closed.** From the 7.4 source. Large folios: ext4, XFS, Btrfs, F2FS, EROFS, FUSE, NFS, SMB client, AFS, zonefs, tmpfs, and block devices, some with conditions. `RWF_ATOMIC`: ext4, XFS, and block devices |
| V10 | tinyfs module under KASAN and lockdep | 18 | **Closed.** Differential, interoperability, crafted-image, and power-cut tests pass on the debug kernel, with no KASAN or lockdep report |
| V11 | Distribution defaults for schedulers and udev rules | 14 | **Open.** Module 14 gives the kernel default, and tells the reader to check the distribution |
| V12 | Alignment with the documents in `book/other/` | All | `book/other/` is empty in this repository. The style follows the Bootlin slides in `book/other/` of the sibling courses, credited in Appendix H |

## 13. Delivered state

| Item | State |
|---|---|
| Modules 01–20 | Written: slides, notes, quizzes, and 82 figures |
| Labs 01–20 | Written, with a start version, a solution, and `check.sh`. The solutions pass in the lab VM |
| Appendices A–I | Written |
| Code | Builds without warnings against Linux 7.4 and libfuse 3.18.3 |
| tinyfs, FUSE and kernel versions | Pass the same differential, interoperability, and damaged-image tests |
| VM measurements | Raw data in `results/`; charts D15-2, D15-3, D15-4, and D18-5 |

Not tested, and stated in the modules concerned:

- Real disks, eMMC, and raw NAND: every measurement comes from a VM
- NFS over TLS, Kerberos, and pNFS
- xfstests on tinyfs, and power cuts at random moments
- The course code on kernels other than 7.4, and on architectures other than x86_64

## 14. Appendices

| Appendix | Content |
|---|---|
| A | Glossary |
| B | Command and `/proc`, `/sys` cheat sheet |
| C | VFS method reference: context, locks held, default behavior |
| D | Mount option reference by filesystem |
| E | Block queue sysfs attributes and scheduler tunables |
| F | Tracepoints and ready-to-use tracing scripts |
| G | Quiz answers and lab solutions |
| H | Bibliography |
| I | Filesystem reference: one detailed sheet per filesystem, and comparison matrices |

## 15. Primary references

Paths are relative to the Linux 7.4 source tree.

| Subject | Source |
|---|---|
| VFS, locking, porting | `Documentation/filesystems/vfs.rst`, `locking.rst`, `porting.rst` |
| Path lookup | `Documentation/filesystems/path-lookup.rst` |
| Mount API and propagation | `Documentation/filesystems/mount_api.rst`, `sharedsubtree.rst` |
| iomap | `Documentation/filesystems/iomap/` |
| Network filesystem library | `Documentation/filesystems/netfs_library.rst` |
| FUSE | `Documentation/filesystems/fuse/` |
| Block layer and schedulers | `Documentation/block/` |
| `/proc/filesystems` | `fs/filesystems.c` |
| `/proc/mounts` | `fs/proc_namespace.c` |
| Reference code for the port | `fs/ramfs/`, `fs/minix/`, `fs/ext2/` |

### Source documents

`book/other/` holds local reference documents. It is excluded from Git by .gitignore. These documents inform the structure and style of the course; text, figures, and exercises are original, and every source used is credited in Appendix H.
