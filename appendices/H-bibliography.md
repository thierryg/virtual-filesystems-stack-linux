# H. Bibliography

The web links were checked in December 2026; lore.kernel.org and the ACM library refuse automated requests, so a person must open those. Paths of the kernel documentation are in `Documentation/` of Linux 7.4; the same pages are on [docs.kernel.org](https://docs.kernel.org).

## H.1 Kernel documentation

| Subject | Path |
|---|---|
| VFS objects and methods | `filesystems/vfs.rst` |
| Locks of each method | `filesystems/locking.rst`, `filesystems/directory-locking.rst` |
| Interface changes, version by version | `filesystems/porting.rst` |
| Path lookup | `filesystems/path-lookup.rst` |
| Mount API and propagation | `filesystems/mount_api.rst`, `filesystems/sharedsubtree.rst` |
| Requirements for a new filesystem | `filesystems/adding-new-filesystems.rst` |
| iomap, network filesystem library | `filesystems/iomap/`, `filesystems/netfs_library.rst` |
| Write errors | `core-api/errseq.rst` |
| Filesystems | `filesystems/ext4/`, `filesystems/xfs/`, `f2fs.rst`, `erofs.rst`, `squashfs.rst`, `ubifs.rst`, `overlayfs.rst` |
| Encryption and integrity | `filesystems/fscrypt.rst`, `filesystems/fsverity.rst`, `admin-guide/device-mapper/verity.rst` |
| NFS and SMB | `filesystems/nfs/`, `filesystems/smb/` |
| FUSE | `filesystems/fuse/`: `fuse.rst`, `fuse-io.rst`, `fuse-io-uring.rst`, `fuse-passthrough.rst` |
| Block layer | `block/blk-mq.rst`, `block/writeback_cache_control.rst`, `block/ioprio.rst`, `block/ublk.rst` |
| Schedulers | `block/bfq-iosched.rst`, `block/kyber-iosched.rst`, `block/deadline-iosched.rst` |
| Queue attributes | `ABI/stable/sysfs-block` |
| Settings | `admin-guide/sysctl/vm.rst`, `fs.rst`, `kernel.rst`; `admin-guide/cgroup-v2.rst` |
| Files of `/proc` | `filesystems/proc.rst` |
| Tracing | `trace/ftrace.rst`, `trace/events.rst`, `trace/kprobetrace.rst` |
| Debugging | `dev-tools/kasan.rst`, `kmemleak.rst`, `kcsan.rst`, `kfence.rst`; `locking/lockdep-design.rst`; `admin-guide/sysrq.rst` |
| Fault injection | `fault-injection/fault-injection.rst`, `block/error-injection.rst`, `admin-guide/device-mapper/dm-flakey.rst`, `log-writes.rst` |
| Tests | `dev-tools/testing-overview.rst`, `dev-tools/kunit/`, `dev-tools/kselftest.rst` |

## H.2 Manual pages

From the [Linux man-pages project](https://man7.org/linux/man-pages/) and from the tools:

- System calls (section 2): `open`, `openat2`, `read`, `pwritev2`, `fsync`, `statx`, `mount`, `fsopen`, `fsconfig`, `fsmount`, `move_mount`, `open_tree`, `mount_setattr`, `statmount`, `listmount`, `umount`, `pivot_root`, `io_uring_enter`, `posix_fadvise`, `fallocate`, `copy_file_range`, `ioprio_set`, `name_to_handle_at`
- Files and formats (section 5): `proc`, `proc_pid_mountinfo`, `proc_filesystems`, `fstab`, `ext4`, `xfs`, `nfs`
- Overviews (section 7): `path_resolution`, `inode`, `mount_namespaces`, `user_namespaces`, `fanotify`; `fuse` is in section 4
- Commands: `mount`, `findmnt`, `mount.fuse3`, `nfsstat`, `blktrace`, `dmsetup`, `veritysetup`, `trace-cmd`

## H.3 Specifications

- [RFC 8881](https://www.rfc-editor.org/rfc/rfc8881): NFS version 4.1. [RFC 7862](https://www.rfc-editor.org/rfc/rfc7862): version 4.2. [RFC 1813](https://www.rfc-editor.org/rfc/rfc1813): version 3
- [RFC 9289](https://www.rfc-editor.org/rfc/rfc9289): RPC with TLS
- [NVM Express specifications](https://nvmexpress.org/specifications/)
- [exFAT file system specification](https://learn.microsoft.com/en-us/windows/win32/fileio/exfat-specification)
- [EROFS documentation](https://erofs.docs.kernel.org/), with the on-disk format

## H.4 Books

- R. Arpaci-Dusseau and A. Arpaci-Dusseau, *[Operating Systems: Three Easy Pieces](https://pages.cs.wisc.edu/~remzi/OSTEP/)*. Free. Read the part on persistence for journals and crash consistency
- J. Corbet, A. Rubini, G. Kroah-Hartman, *[Linux Device Drivers](https://lwn.net/Kernel/LDD3/)*, 3rd edition. Free. The interfaces are old; the ideas about drivers remain
- M. Kerrisk, *[The Linux Programming Interface](https://man7.org/tlpi/)*. File I/O from the side of the application
- B. Gregg, *Systems Performance*, 2nd edition, and *BPF Performance Tools*. Method, then tools

## H.5 Papers

| Paper | Read it for |
|---|---|
| Lee and others, "F2FS: A New File System for Flash Storage", USENIX FAST 2015 | Log-structured design on flash |
| Gao and others, "EROFS: A Compression-friendly Readonly File System for Resource-scarce Devices", USENIX ATC 2019 | Fixed-size output compression |
| Rodeh, Bacik, Mason, "BTRFS: The Linux B-Tree Filesystem", ACM Transactions on Storage, 2013, [doi](https://doi.org/10.1145/2501620.2501623) | Copy-on-write trees |
| Sweeney and others, "Scalability in the XFS File System", USENIX 1996 | Allocation groups |
| Bjørling, Axboe, Nellans, Bonnet, "Linux Block IO: Introducing Multi-queue SSD Access on Multi-core Systems", SYSTOR 2013, [doi](https://doi.org/10.1145/2485732.2485740) | Origin of blk-mq |
| Pillai and others, "All File Systems Are Not Created Equal", USENIX OSDI 2014 | What applications assume about crashes |
| Rebello and others, "Can Applications Recover from fsync Failures?", USENIX ATC 2020 | Behavior after a write error |
| Mohan and others, "Finding Crash-Consistency Bugs with Bounded Black-Box Crash Testing", USENIX OSDI 2018 | Systematic crash tests |
| Vangoor, Tarasov, Zadok, "To FUSE or Not to FUSE", USENIX FAST 2017 | Cost of FUSE. Measured before io_uring and passthrough |

The USENIX papers are free on [usenix.org](https://www.usenix.org/publications/proceedings).

## H.6 Projects

- [xfstests](https://git.kernel.org/pub/scm/fs/xfs/xfstests-dev.git): test suite of the filesystem developers
- [syzkaller](https://github.com/google/syzkaller): kernel fuzzer
- [libfuse](https://github.com/libfuse/libfuse), [bpftrace](https://github.com/bpftrace/bpftrace)
- [fio documentation](https://fio.readthedocs.io/), [btrfs documentation](https://btrfs.readthedocs.io/)
- [LWN.net](https://lwn.net/Kernel/Index/): articles on most changes that this course mentions
- Mailing lists, on [lore.kernel.org](https://lore.kernel.org/): `linux-fsdevel`, `linux-block`, `linux-ext4`, `linux-nfs`; for FUSE, `fuse-devel@lists.linux.dev`

## H.7 Credit

The style of this course, with short slides, full notes, and labs on a real system, follows the training materials of [Bootlin](https://bootlin.com/docs/), in particular *Linux kernel and driver development* with its lab book, distributed under the Creative Commons BY-SA 3.0 license. The text, the figures, and the exercises of this course are original.
