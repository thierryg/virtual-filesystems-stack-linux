# D. Mount option reference by filesystem

This appendix lists every option that the Linux 7.4 parsers accept for the filesystems below. The names come from the `fs_parameter_spec` tables in the source, the defaults from the functions that initialize the filesystem context. `mount(8)` accepts more names than the kernel does (`noauto`, `_netdev`, `x-systemd.*`, `loop`): user space consumes them and the kernel never sees them.

How to read the tables:

- **[no]name** means that the parser accepts both `name` and `noname`.
- **Default** is the state when you give no option. "Config" means that a kernel configuration symbol selects it, and "superblock" that the format tool stored it on disk.
- **Ignored** options are parsed for compatibility and do nothing. Remove them from `/etc/fstab`.
- `/proc/self/mountinfo` shows the options in effect. Most filesystems print only values that differ from the default.

## D.1 Options that every filesystem shares

The VFS handles these options before the filesystem sees them (`vfs_parse_sb_flag()` in `fs/fs_context.c` for superblock flags, `fs/namespace.c` for mount flags).

| Option | Level | Default | Effect |
|---|---|---|---|
| `ro`, `rw` | superblock and mount | `rw` | Read-only. A journaling filesystem can still replay its log on a `ro` mount |
| `sync`, `async` | superblock | `async` | Every write behaves as if the file were opened with `O_SYNC` |
| `dirsync` | superblock | off | Directory updates are synchronous |
| `lazytime`, `nolazytime` | superblock | off (F2FS: on) | Timestamps stay in memory until another reason writes the inode, or 24 hours pass |
| `mand`, `nomand` | superblock | ignored | Mandatory locking was removed; the kernel only warns |
| `nosuid`, `nodev`, `noexec` | mount | off | Ignore set-user-ID bits, refuse device nodes, refuse execution |
| `noatime`, `nodiratime`, `relatime`, `strictatime` | mount | `relatime` | Policy for access time updates |
| `nosymfollow` | mount | off | Path lookup does not follow symbolic links on this mount |
| `source` | context | none | The device or the server name, as `fsconfig(FSCONFIG_SET_STRING, "source", ...)` passes it |

::: embedded
On flash, `noatime` removes a class of writes that nobody needs. `lazytime` is the alternative when an application does read access times.
:::

## D.2 ext4 (also ext3, and ext2 through the ext4 driver)

Table `ext4_param_specs`, defaults in `ext4_set_def_opts()`, both in `fs/ext4/super.c`. The superblock can hold default options (`tune2fs -o`), which apply first.

| Option | Default | Effect |
|---|---|---|
| `bsddf`, `minixdf` | `bsddf` | `statfs()` subtracts the metadata overhead, or not |
| `grpid` = `bsdgroups`, `nogrpid` = `sysvgroups` | `nogrpid` | New files take the group of the directory, or of the process |
| `resuid=`, `resgid=` | superblock (0) | User and group that may use the reserved blocks |
| `sb=` | 1 | Block number of the superblock copy to use |
| `errors=continue\|remount-ro\|panic` | superblock | Reaction to a metadata error |
| `nouid32` | off | Store and expect 16-bit user and group IDs |
| `debug` | off | Print filesystem parameters at mount |
| `user_xattr` | on | User extended attributes. It cannot be turned off any more |
| `acl` | on, config | POSIX access control lists. It cannot be turned off any more |
| `noload` = `norecovery` | off | Do not replay the journal. Use with `ro` only: the result can be inconsistent |
| `commit=N` | 5 | Maximum age of a transaction, in seconds. 0 means the default |
| `min_batch_time=`, `max_batch_time=` | 0, 15000 | How long a synchronous commit waits for company, in microseconds |
| `journal_dev=`, `journal_path=` | superblock | External journal device, by number or by path |
| `[no]journal_checksum` | on with `metadata_csum` | Checksum journal blocks |
| `journal_async_commit` | off | Write the commit block without waiting for the descriptor blocks |
| `journal_ioprio=0..7` | 3 | I/O priority of the commit thread |
| `abort` | off | Simulate a journal abort. For tests |
| `data=ordered\|writeback\|journal` | superblock, else `ordered` | Order between data and metadata. `journal` is deprecated, with removal announced for January 2028 |
| `data_err=ignore\|abort` | `ignore` | Reaction to an error while writing ordered data |
| `barrier`, `barrier=0\|1`, `nobarrier` | on | Cache flush and FUA around commits. Do not disable it on eMMC, SD, or NVMe |
| `usrjquota=`, `grpjquota=`, `jqfmt=vfsold\|vfsv0\|vfsv1` | none | Journaled quota in visible files (old scheme) |
| `quota`, `usrquota`, `grpquota`, `prjquota`, `noquota` | off | Enable quota. With the `quota` feature, quota lives in hidden inodes |
| `dax`, `dax=inode\|always\|never` | `inode` | Direct access to persistent memory, without the page cache |
| `stripe=N` | superblock | Allocation unit for RAID, in blocks |
| `[no]delalloc` | on for ext4 | Choose blocks at writeback, not at `write()` |
| `[no]warn_on_error` | off | `WARN_ON()` on each filesystem error. For tests |
| `debug_want_extra_isize=` | superblock | Size of the extra inode fields. For tests |
| `[no]block_validity` | on | Refuse data blocks that overlap metadata |
| `inode_readahead_blks=N` | 32 | Read-ahead of the inode table, a power of two |
| `auto_da_alloc[=0\|1]`, `noauto_da_alloc` | on | Allocate and write early on replace-by-rename and replace-by-truncate |
| `dioread_nolock`, `nodioread_nolock` = `dioread_lock` | `dioread_nolock` | Buffered writes go to unwritten extents, converted after the I/O |
| `[no]discard` | off | Send discard when a transaction that freed blocks commits. Prefer `fstrim` |
| `init_itable[=N]`, `noinit_itable` | on, N=10 | Zero unused inode tables in the background; wait N times the duration of the last group |
| `max_dir_size_kb=N` | 0 (no limit) | Maximum directory size |
| `test_dummy_encryption[=v1\|v2]` | off | Encrypt with a dummy key. For xfstests |
| `inlinecrypt` | off | Use inline encryption hardware for fscrypt |
| `nombcache` = `no_mbcache` | off | Disable the cache that shares identical xattr blocks |
| `no_prefetch_block_bitmaps` | off | Do not read block bitmaps ahead after mount |
| `mb_optimize_scan=0\|1` | 1 with 16 groups or more | Index free extents by size and order rather than scan groups |
| `[no]buffered_iomap` | off | Buffered I/O through iomap. In development; excludes inline data, verity, encryption, `data=journal`, and files without extents |
| `fc_debug_force`, `fc_debug_max_replay=` | off | Fast commit test hooks, only with `CONFIG_EXT4_DEBUG` |

Ignored: `oldalloc`, `orlov`, `bh`, `nobh`, `i_version`, `mblk_io_submit`, `nomblk_io_submit`, `prefetch_block_bitmaps`, `check=`, `nocheck`, `reservation`, `noreservation`, `journal=`.

::: warning
`Documentation/admin-guide/ext4.rst` still says that `dioread_nolock` is off by default. `ext4_set_def_opts()` turns it on. When a document and the code disagree, `/proc/fs/ext4/<device>/options` shows the options in effect.
:::

## D.3 ext2 (the separate driver)

Table `ext2_param_spec` in `fs/ext2/super.c`. The configuration help marks this driver deprecated, because its timestamps end in 2038 and the ext4 driver mounts the same format.

| Option | Default | Effect |
|---|---|---|
| `bsddf`, `minixdf`, `grpid`, `bsdgroups`, `nogrpid`, `sysvgroups`, `resuid=`, `resgid=`, `sb=`, `errors=`, `nouid32`, `debug` | as ext4 | Same meaning as for ext4 |
| `[no]user_xattr`, `[no]acl` | config | Extended attributes and access control lists |
| `[no]reservation` | on | Block reservation window for each open file |
| `quota`, `usrquota`, `grpquota`, `noquota` | off | Visible quota files |

Ignored or without effect in 7.4: `oldalloc`, `orlov`, `nobh`, `xip`, `dax`.

## D.4 XFS

Table `xfs_fs_parameters` in `fs/xfs/xfs_super.c`. XFS stores most of its configuration in the superblock, so few options matter.

| Option | Default | Effect |
|---|---|---|
| `logbufs=2..8` | 8 | Number of log buffers in memory |
| `logbsize=` | 32k, or the log stripe unit if larger | Size of each log buffer: 16k to 256k |
| `logdev=`, `rtdev=` | none | External log device and realtime device |
| `wsync` | off | Namespace operations are synchronous |
| `noalign`, `swalloc` | off | Ignore stripe alignment; round allocations to the stripe width |
| `sunit=`, `swidth=` | superblock | Stripe unit and width, in 512-byte units |
| `nouuid` | off | Mount although another filesystem with the same UUID is mounted (snapshots) |
| `grpid` = `bsdgroups`, `nogrpid` = `sysvgroups` | `nogrpid` | Group of new files |
| `allocsize=` | dynamic | Fixed preallocation beyond the end of file for buffered writes: a page to 1 GiB, power of two |
| `norecovery` | off | Skip log recovery; requires `ro` |
| `inode64`, `inode32` | `inode64` | Place inodes anywhere, or only where the number fits in 32 bits |
| `largeio`, `nolargeio` | `nolargeio` | Report the stripe width as `st_blksize` |
| `filestreams` | off | Keep the files of one directory in one allocation group |
| `quota` = `usrquota` = `uquota`, `grpquota` = `gquota`, `prjquota` = `pquota`, `noquota` | off | Quota accounting and enforcement for users, groups, and projects |
| `uqnoenforce` = `qnoenforce`, `gqnoenforce`, `pqnoenforce` | off | Account, but do not enforce |
| `[no]discard` | off | Online discard. Prefer `fstrim` |
| `dax`, `dax=inode\|always\|never` | `inode` | Direct access to persistent memory |
| `max_open_zones=` | from the device | Zones open at a time on a zoned realtime device |
| `lifetime`, `nolifetime` | `lifetime` | Use write-lifetime hints to choose a zone |
| `max_atomic_write=` | computed | Largest software atomic write to support, which sizes the log reservation |
| `errortag=` | none | Error injection, only with `CONFIG_XFS_DEBUG` |

Accepted with a warning, no effect: `attr2`, `noattr2`, `ikeep`, `noikeep`.

## D.5 Btrfs

Table `btrfs_fs_parameters` in `fs/btrfs/super.c`. Except `subvol=`, `subvolid=`, and the generic mount flags, options apply to the whole filesystem, not to one subvolume: the first mount decides.

| Option | Default | Effect |
|---|---|---|
| `[no]acl` | on, config | POSIX access control lists |
| `[no]autodefrag` | off | Queue files with small random writes for defragmentation |
| `[no]barrier` | on | Flush device caches around the superblock write |
| `commit=N` | 30 | Seconds between transaction commits; above 300 the kernel warns |
| `compress[=zlib\|lzo\|zstd[:level]]`, `compress=no` | off | Compress when the first try looks useful. Without a value: zlib. zlib and zstd default to level 3 |
| `compress-force[=...]` | off | Compress even when the heuristic says no |
| `[no]datacow` | on | `nodatacow` overwrites data in place: no data checksum, no compression |
| `[no]datasum` | on | Checksums of file data |
| `degraded` | off | Mount although devices are missing |
| `device=PATH` | none | Member device to scan before mount; can repeat |
| `discard[=sync\|async]`, `nodiscard` | `async` if the devices support discard | Discard freed extents. The bare word means `sync` |
| `fatal_errors=bug\|panic` | `bug` | Action on an internal fatal error |
| `[no]flushoncommit` | off | Write all dirty data at each commit |
| `max_inline=N` | 2048 | Largest file stored inside the metadata tree |
| `metadata_ratio=N` | 0 | Allocate a metadata chunk after every N data chunks |
| `skip_balance` | off | Do not resume an interrupted balance |
| `space_cache[=v1\|v2]`, `nospace_cache`, `clear_cache` | `v2` when the filesystem has the free space tree | `v1` is no longer used. `clear_cache` rebuilds |
| `rescan_uuid_tree` | off | Rebuild the UUID tree |
| `[no]ssd`, `[no]ssd_spread` | `ssd` on non-rotational devices | Allocation in larger clusters; `ssd_spread` insists on unused space |
| `subvol=PATH`, `subvolid=N` | default subvolume | Subvolume to mount |
| `thread_pool=N` | min(CPUs + 2, 8) | Upper limit of worker threads |
| `[no]treelog` | on | Log tree that makes `fsync()` cheap. `notreelog` turns each `fsync()` into a full commit |
| `user_subvol_rm_allowed` | off | Owners can delete their subvolumes without `CAP_SYS_ADMIN` |
| `rescue=` | none | Recovery tools; all require a `ro` mount: `usebackuproot[_0..3]`, `nologreplay`, `ignorebadroots`, `ignoredatacsums`, `ignoremetacsums`, `ignoresuperflags`, their short forms `ibadroots`, `idatacsums`, `imetacsums`, `isuperflags`, or `all` |
| `norecovery` | off | Alias of `rescue=nologreplay` |
| `[no]enospc_debug` | off | Print the space accounts on ENOSPC |
| `fragment=data\|metadata\|all`, `ref_verify`, `ref_tracker` | off | Debug builds only |

## D.6 F2FS

Table `f2fs_param_specs`, defaults in `default_options()`, both in `fs/f2fs/super.c`.

| Option | Default | Effect |
|---|---|---|
| `background_gc=on\|off\|sync` | `on` | Garbage collection when the device is idle; `sync` uses the foreground algorithm |
| `[no]gc_merge` | off | The background thread also serves foreground requests |
| `atgc` | off | Age-threshold garbage collection |
| `disable_roll_forward` | off | Ignore data synchronized after the last checkpoint |
| `norecovery` | off | The same, read-only |
| `[no]discard` | on if the device supports it | Discard cleaned segments in the background |
| `discard_unit=block\|segment\|section` | `block`; `section` on zoned devices | Granularity of discard |
| `active_logs=2\|4\|6` | 6 | Number of open logs that separate hot, warm, and cold blocks |
| `mode=adaptive\|lfs` | `adaptive`; `lfs` on zoned devices | `lfs` never overwrites in place. `fragment:segment` and `fragment:block` are for tests |
| `alloc_mode=default\|reuse` | `default`; `reuse` on small volumes | Prefer new segments, or reuse the start of the device |
| `fsync_mode=posix\|strict\|nobarrier` | `posix` | `strict` gives the ordering that ext4 and XFS give |
| `[no]barrier` | on | Issue cache flushes |
| `[no]flush_merge` | on for `rw` | Merge concurrent cache flushes |
| `[no]checkpoint_merge` | on | A kernel thread merges checkpoint requests |
| `checkpoint=enable\|disable[:N[%]]` | `enable` | `disable` keeps the state of the mount as the recovery point |
| `data_flush` | off | Write file data before each checkpoint |
| `fastboot` | off | Trade performance for a shorter next mount |
| `nat_bits` | off | Bitmaps of full and empty NAT blocks, for a faster mount |
| `[no]user_xattr`, `[no]acl` | on, config | Extended attributes and access control lists |
| `[no]inline_xattr`, `inline_xattr_size=` | on | Store attributes in the inode block |
| `[no]inline_data`, `[no]inline_dentry` | on | Store small files and small directories in the inode block |
| `[no]extent_cache` | on | Cache of extents for reads |
| `age_extent_cache` | off | Track the update frequency of extents to choose the temperature |
| `disable_ext_identify` | off | Ignore the list of cold and hot file extensions |
| `reserve_root=`, `reserve_node=`, `resuid=`, `resgid=` | 0 | Blocks and nodes reserved for a privileged user |
| `compress_algorithm=lzo\|lz4[:3-16]\|zstd[:1-22]\|lzo-rle` | `lz4` | Algorithm; requires the `compression` feature |
| `compress_log_size=2..8` | 2 | Cluster size: 4 KiB shifted by this value |
| `compress_extension=`, `nocompress_extension=` | none | File extensions to compress or to skip; `*` compresses all |
| `compress_chksum`, `compress_cache` | off | Checksum compressed clusters; cache compressed blocks |
| `compress_mode=fs\|user` | `fs` | Compress automatically, or only through ioctls |
| `[no]lazytime` | on | Same as the generic option |
| `quota`, `usrquota`, `grpquota`, `prjquota`, `noquota` | off | Quota accounting |
| `usrjquota[=]`, `grpjquota[=]`, `prjjquota[=]`, `jqfmt=` | none | Journaled quota in visible files |
| `test_dummy_encryption[=v1\|v2]`, `inlinecrypt` | off | Test encryption; inline encryption hardware |
| `memory=normal\|low` | `normal` | `low` saves memory at the cost of speed |
| `errors=remount-ro\|continue\|panic` | `continue` | Reaction to a critical error |
| `lookup_mode=perf\|compat\|auto` | `perf` | Lookup in case-insensitive directories: hash only, or with a linear fallback |
| `resizable_tail_secno=N` | 0 | Sections at the end that pinned files must avoid, so that the volume can shrink |
| `fault_injection=`, `fault_type=` | off | Fault injection, with `CONFIG_F2FS_FAULT_INJECTION` |

Deprecated, without effect: `heap`, `no_heap`.

::: embedded
`errors=continue` and `fsync_mode=posix` are the defaults. A product that must stop on corruption sets `errors=remount-ro`. A database that relies on the order of a rename and an `fsync()` needs `fsync_mode=strict`.
:::

## D.7 EROFS

Table `erofs_fs_parameters`, defaults in `erofs_default_options()`, both in `fs/erofs/super.c`.

| Option | Default | Effect |
|---|---|---|
| `[no]user_xattr`, `[no]acl` | on, config | Extended attributes and access control lists |
| `cache_strategy=disabled\|readahead\|readaround` | `readaround` | Which compressed blocks stay in memory after a read |
| `dax`, `dax=always\|never` | off | Direct access for uncompressed files on persistent memory |
| `device=PATH` | none | Extra blob device, in the order of the device table; can repeat |
| `source=PATH` or file descriptor | none | Image; a regular file works without a loop device with `CONFIG_EROFS_FS_BACKED_BY_FILE` |
| `[no]directio` | off | Read a file-backed image with direct I/O |
| `fsoffset=N` | 0 | Byte offset of the filesystem in the device or file, a multiple of the block size |
| `superblock_share` | off | File-backed mounts of the same image share one superblock |
| `inode_share`, `domain_id=` | off | Share page cache between files with the same fingerprint, inside a domain. Experimental, `CONFIG_EROFS_FS_PAGE_CACHE_SHARE` |

## D.8 SquashFS

Table `squashfs_fs_parameters` in `fs/squashfs/super.c`.

| Option | Default | Effect |
|---|---|---|
| `errors=continue\|panic` | `continue` | Reaction to a decompression error |
| `threads=single\|multi\|percpu\|N` | config (`single`) | Decompressors in parallel. Requires `CONFIG_SQUASHFS_CHOICE_DECOMP_BY_MOUNT`; a number requires `CONFIG_SQUASHFS_MOUNT_DECOMP_THREADS` |

## D.9 UBIFS

Table `ubifs_fs_param_spec` in `fs/ubifs/super.c`. The source is a UBI volume: `ubi0:rootfs`, `ubi0_1`, or `/dev/ubi0_1`.

| Option | Default | Effect |
|---|---|---|
| `bulk_read`, `no_bulk_read` | `no_bulk_read` | Read ahead when a file is contiguous on flash |
| `chk_data_crc`, `no_chk_data_crc` | `no_chk_data_crc` | Check the CRC of data nodes on every read. Metadata CRCs are always checked |
| `compr=none\|lzo\|zlib\|zstd` | superblock | Compressor for new data |
| `assert=report\|read-only\|panic` | `read-only` | Action when an internal assertion fails |
| `auth_key=`, `auth_hash_name=` | none | Key in the kernel keyring and hash, for an authenticated filesystem |

Ignored: `fast_unmount`, `norm_unmount`, `ubi=`, `vol=` (the UBI layer and early boot code use the last two).

## D.10 JFFS2

Table `jffs2_fs_parameters` in `fs/jffs2/super.c`. The source is an MTD device: `mtd3`, `mtd:name`, or `/dev/mtdblock3`.

| Option | Default | Effect |
|---|---|---|
| `compr=none\|lzo\|zlib` | config (priority mode) | Force one compressor for new nodes |
| `rp_size=N` | 0 | Space reserved for a privileged user, in KiB |

## D.11 tmpfs

Table `shmem_fs_parameters` in `mm/shmem.c`. `size=`, `nr_blocks=`, and `nr_inodes=` accept the suffixes k, m, and g; `size=` also accepts `%`.

| Option | Default | Effect |
|---|---|---|
| `size=`, `nr_blocks=` | half of the RAM | Limit in bytes or in pages. 0 means no limit |
| `nr_inodes=` | half the number of RAM pages | Limit of inodes |
| `mode=`, `uid=`, `gid=` | 1777, the mounter | Mode and owner of the root directory |
| `huge=never\|always\|within_size\|advise` | `never`, config | Use of huge folios |
| `mpol=` | `default` | NUMA (non-uniform memory access) policy |
| `inode32`, `inode64` | config | Width of inode numbers |
| `noswap` | off | Pages never go to swap |
| `quota`, `usrquota`, `grpquota` | off | Quota, kept in memory |
| `usrquota_block_hardlimit=`, `usrquota_inode_hardlimit=`, `grpquota_block_hardlimit=`, `grpquota_inode_hardlimit=` | none | Default limit for each user or group |
| `casefold[=utf8-VERSION]`, `strict_encoding` | off | Case-insensitive directories (with `chattr +F`); refuse invalid UTF-8 |

::: embedded
Two tmpfs mounts of 50% each can take all memory. Set `size=` on `/tmp`, `/run`, and every other tmpfs of a small system, and test what your daemons do on `ENOSPC`.
:::

## D.12 overlayfs

Table `ovl_parameter_spec`, defaults in `ovl_init_fs_context()`, both in `fs/overlayfs/params.c`. Module parameters and `CONFIG_OVERLAY_FS_*` symbols set the values marked "module".

| Option | Default | Effect |
|---|---|---|
| `lowerdir=A:B::C` | none | Read-only layers, top first; layers after `::` hold data only |
| `lowerdir+=`, `datadir+=` | none | Append one lower layer or one data-only layer; accepts a file descriptor |
| `upperdir=`, `workdir=` | none | Writable layer and its work directory, on the same filesystem |
| `default_permissions` | off | Check permissions with the mode bits only |
| `redirect_dir=on\|off\|follow\|followdata\|nofollow` | module | Record a renamed directory with an extended attribute, or only follow existing records |
| `index=on\|off` | module | Index of copied-up inodes: keeps hard links together |
| `uuid=off\|null\|auto\|on` | `auto` | Identity of the filesystem and of its file handles |
| `nfs_export=on\|off` | module | File handles for NFS; requires `index=on` |
| `xino=off\|auto\|on` | module | Put the layer number in high inode number bits, so that `st_ino` is stable |
| `metacopy=on\|off` | module | Copy up only metadata for `chmod` or `chown` |
| `verity=off\|on\|require` | `off` | Check the fs-verity digest of the lower file of a metadata copy |
| `userxattr` | off | Use `user.overlay.*` attributes, for unprivileged mounts |
| `fsync=auto\|strict\|volatile` | `auto` | Durability of copy-up. `strict` also synchronizes directories; `volatile` skips all synchronization |
| `volatile` | off | Alias of `fsync=volatile` |
| `[no]override_creds` | on | Access layers with the credentials of the process that mounted, or of the caller |

::: warning
After a crash of a `volatile` mount, delete the upper and work directories. The kernel leaves a mark in `workdir/work/incompat/volatile` and refuses the next mount until you do.
:::

## D.13 FAT: vfat and msdos

Tables `fat_param_spec`, `vfat_param_spec`, and `msdos_param_spec`, defaults in `fat_init_fs_context()`, all in `fs/fat/inode.c`.

| Option | Default | Effect |
|---|---|---|
| `uid=`, `gid=` | the mounter | Owner of all files: FAT stores none |
| `umask=`, `dmask=`, `fmask=` | umask of the process | Permission bits to remove |
| `allow_utime=` | from `dmask` | Who else may set timestamps |
| `codepage=` | config (437) | Character set of short names |
| `iocharset=` (vfat) | config (`iso8859-1`) | Character set of long names as user space sees them |
| `utf8[=bool]` (vfat) | config (off) | Convert long names to UTF-8. Prefer it to `iocharset=utf8` |
| `shortname=lower\|win95\|winnt\|mixed` (vfat) | `mixed` | Case rules for short names |
| `uni_xlate[=bool]`, `nonumtail[=bool]` (vfat) | off | Escape characters without translation; avoid the `~1` suffix |
| `rodir` (vfat) | off | Honor the read-only attribute on directories |
| `check=relaxed\|normal\|strict` (`r`, `n`, `s`) | `normal` | Strictness of name checks |
| `usefree` | off | Trust the free cluster count of the FSINFO sector |
| `nocase` | off | Do not convert the case of short names |
| `quiet` | off | Silently ignore `chmod` and `chown` |
| `showexec` | off | Only .EXE, .COM, and .BAT files are executable |
| `sys_immutable` | off | Files with the system attribute are immutable |
| `flush` | off | Start writeback early, when the last writer closes a file. For removable media |
| `tz=UTC`, `time_offset=MIN` | kernel time zone | Interpretation of the local timestamps on disk |
| `errors=continue\|remount-ro\|panic` | `remount-ro` | Reaction to a corruption |
| `discard` | off | Discard freed clusters |
| `nfs[=stale_rw\|nostale_ro]` | off | Support for NFS export |
| `dos1xfloppy` | off | Accept a floppy without a parameter block |
| `debug` | off | Print the geometry at mount |
| `[no]dots`, `dotsOK=` (msdos) | off | Hidden files get a leading dot |

Ignored: `conv=`, `fat=`, `blocksize=`, `cvf_format=`, `cvf_options=`, `posix`.

## D.14 exFAT

Table `exfat_parameters` in `fs/exfat/super.c`.

| Option | Default | Effect |
|---|---|---|
| `uid=`, `gid=`, `umask=`, `dmask=`, `fmask=`, `allow_utime=` | as for vfat | Owner and permissions |
| `iocharset=` | config (`utf8`) | Character set of names |
| `errors=continue\|panic\|remount-ro` | `remount-ro` | Reaction to a corruption |
| `[no]discard` | off | Discard freed clusters |
| `keep_last_dots` | off | Keep trailing dots in names, which Windows removes |
| `sys_tz` | off | Use the kernel time zone when the entry has none |
| `time_offset=MIN` | 0 | Offset from UTC, from -1440 to 1440 minutes |
| `[no]zero_size_dir` | off | New directories take no cluster |

Ignored: `utf8`, `debug`, `namecase=`, `codepage=`.

## D.15 NTFS: two drivers

Linux 7.4 contains two read-write drivers: `ntfs` (`fs/ntfs`, added in 7.1) and `ntfs3` (`fs/ntfs3`). The type that you give to `mount` selects the driver, and the option names differ.

### ntfs

Table `ntfs_parameters` in `fs/ntfs/super.c`.

| Option | Default | Effect |
|---|---|---|
| `uid=`, `gid=` | 0 | Owner of files without Linux metadata |
| `umask=`, `dmask=`, `fmask=` | 0 | Permission bits to remove. The documentation announces 0177 and 0077, the code starts at 0: set them |
| `iocharset=` (`nls=` is deprecated) | config | Character set of names |
| `errors=continue\|remount-ro\|panic` | `continue` | Reaction to a critical error |
| `show_sys_files` = `showmeta` | off | List the system files of the volume |
| `case_sensitive`, `nocase` | `case_sensitive` | Name comparison |
| `sparse`, `disable_sparse` | `sparse` | Create holes |
| `mft_zone_multiplier=1..4` | 1 | Space reserved for the master file table: 12.5% for each unit |
| `preallocated_size=` | 64 KiB | Preallocation for appending writes |
| `acl` | off | POSIX access control lists |
| `sys_immutable` | off | Protect system files |
| `nohidden`, `hide_dot_files` | off | Hide files with the hidden attribute; hide dot files |
| `windows_names` | off | Refuse names that Windows refuses |
| `discard` | off | Discard freed clusters |
| `native_symlink=raw\|rel` | `raw` | Return absolute targets as stored, or relative to the volume root |
| `symlink=wsl\|native` | `wsl` | Kind of symbolic link to create |
| `streams_interface=none\|windows` | `none` | Meaning of `file:stream` names |

### ntfs3

Table `ntfs_fs_parameters` in `fs/ntfs3/super.c`.

| Option | Default | Effect |
|---|---|---|
| `uid=`, `gid=` | the mounter | Owner of files without Linux metadata |
| `umask=`, `dmask=`, `fmask=` | umask of the process | Permission bits to remove |
| `iocharset=` | config | Character set of names |
| `force` | off | Mount a volume marked dirty. Not recommended |
| `sparse` | off | Create new files as sparse files |
| `prealloc[=bool]` | on | Generous preallocation for growing files |
| `delalloc[=bool]` | off | Choose clusters at writeback |
| `acl[=bool]` | on, config | POSIX access control lists |
| `ads[=bool]` | on | Alternate data streams through `file:stream` |
| `ugm[=bool]` | on | Store user, group, and mode in extended attributes of new files |
| `nocase` | off | Case-insensitive lookup |
| `nohidden`, `hide_dot_files`, `windows_names`, `showmeta`, `sys_immutable`, `discard` | off | As above |

## D.16 NFS client

Table `nfs_fs_parameters` in `fs/nfs/fs_context.c`. `mount.nfs` negotiates some values before it calls the kernel, in particular the version.

| Option | Default | Effect |
|---|---|---|
| `vers=` = `nfsvers=`, `v2`, `v3`, `v4`, `v4.0`, `v4.1`, `v4.2`, `minorversion=` | negotiated by `mount.nfs` | Protocol version |
| `proto=tcp\|tcp6\|udp\|udp6\|rdma\|rdma6`, `tcp`, `udp`, `rdma` | `tcp` | Transport. UDP is disabled by `CONFIG_NFS_DISABLE_UDP_SUPPORT`, on by default |
| `port=`, `addr=`, `clientaddr=` | 2049, resolved | Server port, server address, callback address (4.0) |
| `mountaddr=`, `mounthost=`, `mountport=`, `mountproto=`, `mountvers=` | from the server | MOUNT protocol of NFSv2 and v3 |
| `rsize=`, `wsize=` | server value, at most 1 MiB | Largest READ and WRITE |
| `bsize=` | from `wsize` | Block size that `statfs()` reports |
| `namlen=` | from the server | Maximum name length |
| `hard`, `soft`, `softerr` | `hard` | Retry forever, or fail with EIO, or with ETIMEDOUT |
| `[no]softreval` | off; on with `softerr` | Trust cached attributes when the server does not answer |
| `timeo=` | 600 (TCP), 11 (UDP) | First timeout, in tenths of a second |
| `retrans=` | 2 (TCP), 3 (UDP) | Retransmissions before a major timeout |
| `fatal_neterrors=default\|none\|ENETDOWN:ENETUNREACH` | `default` | Fail at once when the network is unreachable. By default this applies outside the initial network namespace |
| `acregmin=`, `acregmax=`, `acdirmin=`, `acdirmax=` | 3, 60, 30, 60 | Life of cached attributes of files and directories, in seconds |
| `actimeo=` | none | Sets the four values above |
| `[no]ac` | on | `noac` disables attribute caching and makes writes synchronous |
| `[no]cto` | on | Close-to-open consistency: revalidate at `open()` |
| `lookupcache=all\|pos\|positive\|none` | `all` | Which lookup results to cache |
| `write=lazy\|eager\|wait` | `lazy` | When to send dirty data to the server |
| `[no]alignwrite` | on | Extend a write to the full folio when safe |
| `[no]rdirplus`, `rdirplus=none\|force` | automatic | READDIR that also returns attributes |
| `[no]lock`, `local_lock=none\|flock\|posix\|all` | `lock`, `none` | Locks on the server or only local |
| `[no]acl` | on | NFSACL side protocol of v3 |
| `[no]posix` | off | Ask for the POSIX path limits (v3 PATHCONF) |
| `sec=sys\|none\|null\|krb5\|krb5i\|krb5p\|...` | negotiated, else `sys` | Security flavor; several can be given, separated by colons |
| `xprtsec=none\|tls\|mtls`, `cert_serial=`, `privkey_serial=` | `none` | Transport security (RPC with TLS) and its keys |
| `nconnect=1..16`, `max_connect=1..16` | 1, 1 | TCP connections for one address; addresses for one server |
| `[no]trunkdiscovery` | off | Look for other addresses of the server |
| `[no]resvport` | on | Use a source port below 1024 |
| `[no]sharecache` | on | Mounts of the same export share caches |
| `[no]fsc`, `fsc=TAG` | off | Local persistent cache through FS-Cache |
| `[no]migration` | off | Follow an NFSv4 migration |
| `sloppy` | off | Ignore unknown options |

Consumed by `mount.nfs`, without effect in the kernel: `bg`, `fg`, `retry=`. Deprecated, without effect: `intr`, `nointr`.

::: embedded
`hard` is the default for a good reason: `soft` can lose written data without an error that the application sees in time. For a root filesystem over NFS, keep `hard`. For a diagnostic share that must never block the device, use `soft` or `softerr`, mounted read-only.
:::

## D.17 SMB client: cifs and smb3

Table `smb3_fs_parameters` (123 entries), defaults in `smb3_init_fs_context()`, both in `fs/smb/client/fs_context.c`. `mount.cifs` reads the credentials file and resolves the name.

**Connection and identity**

| Option | Default | Effect |
|---|---|---|
| `source=`, `ip=` = `addr=`, `port=`, `srcaddr=` | port 445 | Share, server address, server port, local address |
| `vers=` | 2.1 or later, negotiated | Dialect: `1.0`, `2.0`, `2.1`, `3`, `3.0`, `3.0.2` = `3.02`, `3.1.1` = `3.11`, `default` |
| `ver=` | 1 | Version of the mount helper interface, not of the protocol |
| `user=` = `username=`, `pass=` = `password=`, `pass2=` = `password2=` | none | Credentials; the second password helps key rotation |
| `domain=` = `dom=`, `domainauto` | none | Domain; take it from the server challenge |
| `sec=` | negotiated | `krb5`, `krb5i`, `ntlmssp`, `ntlmsspi`, `ntlmv2`, `ntlmv2i`, `none`. `krb5p` is refused: use `krb5` with `seal` |
| `sign`, `seal` | negotiated | Require signing; require encryption |
| `ignore_signature` = `signloosely` | off | Sign but do not check. For tests only |
| `multiuser` | off | Each user connects with their own credentials |
| `cruid=` | current user | Owner of the Kerberos credentials cache |
| `upcall_target=app\|mount` | `app` | Namespace in which the credentials helper runs |
| `netbiosname=`, `servern=`, `[no]nbsessinit` | host name, autodetect | NetBIOS session names, for port 139 |
| `rdma` | off | SMB Direct transport |
| `[no]multichannel`, `max_channels=1..16` | off, 1 | Several connections; `multichannel` alone gives 2 |
| `nosharesock` | off | Do not share the TCP connection with other mounts |
| `[no]tcpnodelay`, `noblocksend`, `noautotune` | off | Socket tuning |
| `witness` | off | Witness protocol for clusters. Experimental |
| `rootfs` | off | Root filesystem over SMB, with `CONFIG_CIFS_ROOT` |
| `[no]unicode`, `iocharset=` | autodetect, config | Encoding on the wire and in user space |
| `sloppy` | off | Ignore unknown options |

**Reliability, sizes, and caching**

| Option | Default | Effect |
|---|---|---|
| `[no]hard`, `[no]soft` | `soft` | Retry when the server does not answer, or return an error. The opposite of NFS |
| `retrans=` | 0 | Retransmissions for a `soft` mount |
| `echo_interval=1..600` | 60 | Seconds between keep-alive requests |
| `max_credits=20..60000` | from the server | Limit of requests in flight |
| `[no]persistenthandles`, `[no]resilienthandles`, `handletimeout=` | negotiated, 0 | Handles that survive a reconnection; timeout in milliseconds, at most 16 minutes |
| `rsize=`, `wsize=` | negotiated | Largest read and write |
| `bsize=` | 1 MiB | Block size reported to applications: 16 KiB to 16 MiB |
| `rasize=` | from `rsize` | Read-ahead size: 1 MiB to 32 MiB |
| `min_enc_offload=` = `esize=` | 0 | Decrypt larger reads in a worker thread |
| `cache=strict\|loose\|none\|ro\|singleclient` | `strict` | Page cache rules. `loose` can return stale data; `ro` and `singleclient` promise that nobody else writes |
| `acregmax=`, `acdirmax=`, `actimeo=` | 1 | Life of cached attributes, in seconds |
| `closetimeo=` | 1 | Delay before a cached handle closes, in seconds |
| `[no]handlecache`, `max_cached_dirs=` | on, 16 | Cache of directory leases |
| `[no]lease` | on | Ask for leases and oplocks |
| `[no]strictsync` | on | `fsync()` sends an SMB flush |
| `fsc` | off | Local persistent cache through FS-Cache |
| `compress` | off | SMB compression. Experimental, `CONFIG_CIFS_COMPRESSION` |
| `nosparse`, `nodelete` | off | Do not create sparse files; refuse deletions |
| `snapshot=` | 0 | Mount a previous version, by time stamp |

**Ownership, permissions, and names**

| Option | Default | Effect |
|---|---|---|
| `uid=`, `gid=`, `[no]forceuid`, `[no]forcegid` | the mounter | Owner when the server gives none; `uid=` implies `forceuid` |
| `file_mode=`, `dir_mode=` = `dirmode=` | 0755 | Modes when the server gives none |
| `[no]perm`, `[no]dynperm`, `[no]setuids` | `perm`, off, off | Check permissions on the client; keep changed modes in memory; send the caller's IDs on creation |
| `cifsacl`, `modefromsid` = `modesid`, `idsfromsid` = `setuidfromacl` | off | Map access control lists to modes; store mode and owner in special security identifiers |
| `backupuid=`, `backupgid=` | none | Open files with backup intent |
| `[no]user_xattr`, `[no]acl` | on | Extended attributes and access control lists |
| `[no]unix` = `[no]linux` = `[no]posix`, `[no]posixpaths` | negotiated, on | POSIX extensions of the protocol |
| `nocase` = `ignorecase` | off | Case-insensitive names |
| `[no]mapposix`, `mapchars`, `nomapchars` | `mapposix` | How to store characters that Windows reserves |
| `[no]serverino` | on | Inode numbers of the server |
| `reparse=default\|none\|nfs\|wsl` | `default` | How to create special files |
| `symlink=default\|none\|native\|unix\|mfsymlinks\|sfu\|nfs\|wsl`, `symlinkroot=` | `default` | How to create symbolic links; prefix for absolute native targets |
| `mfsymlinks`, `[no]sfu`, `[no]nativesocket` | off, off, on | Older encodings of links, devices, and sockets |
| `[no]brl`, `forcemandatorylock` = `forcemand`, `locallease`, `rwpidforward` | `brl` | Byte-range locks and leases |
| `nodfs` | off | Do not follow Distributed File System referrals |
| `[no]intr` | off | Parsed, but no other code reads the value |

Ignored: `guest`, `noatime`, `relatime`, `_netdev`, `[no]suid`, `[no]exec`, `[no]dev`, `[no]mand`, `[no]auto`, `cred=`, `credentials=`, `unc=`, `prefixpath=`. `noac` prints a warning and does nothing.

::: note
In 7.4 the parser stores the negated value for `setuids`: `nosetuids` turns the behavior on and `setuids` turns it off (`smb3_fs_context_parse_param()`). Check `/proc/self/mountinfo` before you rely on it.
:::

## D.18 9p

Table `v9fs_param_spec` in `fs/9p/v9fs.c`, defaults in `v9fs_init_fs_context()` in `fs/9p/vfs_super.c`.

| Option | Default | Effect |
|---|---|---|
| `source=` | none | Address, or mount tag for virtio |
| `trans=tcp\|unix\|fd\|virtio\|rdma\|xen` | a registered default: virtio or xen | Transport module |
| `version=9p2000\|9p2000.u\|9p2000.L` | `9p2000.L` | Protocol variant; the last one carries Linux semantics |
| `msize=` | 128 KiB plus a header | Largest message. Raise it for throughput |
| `cache=none\|readahead\|mmap\|loose\|fscache`, or a bit mask | `none` | `loose` assumes that nobody else changes the files |
| `cachetag=` | none | Name of the persistent cache |
| `access=user\|any\|client\|UID` | `client` for .L, else `user` | One attachment for each user, one for all, checks on the client, or one user only |
| `posixacl` | off | Access control lists on the client; requires `access=client` |
| `uname=`, `aname=` | `nobody`, empty | User name and exported tree of the attach request |
| `dfltuid=`, `dfltgid=` | 65534 | Owner when the server gives none |
| `afid=` | none | Authentication channel |
| `noextend`, `nodevmap`, `noxattr` | off | Plain 9P2000 semantics; show devices as plain files; no extended attributes |
| `directio`, `ignoreqv` | off | Bypass the page cache; ignore the version field of a file |
| `negtimeout=` | 0 | Life of negative lookups |
| `locktimeout=` | 30 s | Delay between two attempts for a blocked lock |
| `debug=` | 0 | Mask of debug messages |
| `port=`, `privport` | 564 (5640 for RDMA) | TCP port; use a reserved source port |
| `rfdno=`, `wfdno=` | none | File descriptors for `trans=fd` |
| `sq=`, `rq=`, `timeout=` | 32, 32, 30000 ms | Queue depths and timeout for RDMA |

## D.19 FUSE, fuseblk, and virtiofs

Tables `fuse_fs_parameters` in `fs/fuse/inode.c` and `virtio_fs_parameters` in `fs/fuse/virtio_fs.c`. The library consumes its own options, such as `auto_unmount` or `max_idle_threads`; the rest of the configuration travels in the `FUSE_INIT` exchange (module 16).

| Option | Default | Effect |
|---|---|---|
| `fd=` | required | Open descriptor of `/dev/fuse` |
| `rootmode=`, `user_id=`, `group_id=` | required | File type of the root, and owner of the mount |
| `default_permissions` | off | The kernel checks the mode bits. Without it, the server decides |
| `allow_other` | off | Other users can access the mount. `/etc/fuse.conf` controls it for users |
| `max_read=` | no limit | Largest read request |
| `blksize=` | 512 | Block size, for `fuseblk` only |
| `source=`, `subtype=` | none | Names shown in `mountinfo` |
| `dax`, `dax=always\|never\|inode` (virtiofs) | `inode` when the device has a window | Map host pages in the guest without a copy |

## D.20 Options that matter on a product

| Goal | Option | Filesystems |
|---|---|---|
| Fewer writes to flash | `noatime`, larger `commit=` | all; ext4, Btrfs |
| Stop on corruption | `errors=remount-ro` | ext4, F2FS, FAT, exFAT |
| Restart on corruption | `errors=panic` with a watchdog | ext4, F2FS, FAT |
| Bounded RAM use | `size=`, `nr_inodes=` | tmpfs |
| Data-independent `fsync()` order | `fsync_mode=strict` | F2FS |
| Reset to factory state at each boot | overlay with the upper layer on tmpfs | overlayfs |
| Trusted lower layer | `verity=require` | overlayfs |
| Untrusted media | `nosuid,nodev,noexec` | FAT, exFAT, NTFS |
| No journal replay for forensics | `ro,noload` or `ro,norecovery` | ext4, XFS |

Keep barriers on. A cache flush costs a few milliseconds; `nobarrier` on a device with a volatile cache trades them for a filesystem that a power cut can destroy.
