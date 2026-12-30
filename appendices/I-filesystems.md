# I. Filesystem reference

This appendix has one sheet for every filesystem type in the Linux 7.4 tree, then matrices that compare them. The list comes from the calls to `register_filesystem()` and from the internal types that only the kernel mounts. The cells of the matrices come from the source: flags of `struct file_system_type`, operations that a filesystem implements, calls such as `mapping_set_large_folios()`. When a fact comes from elsewhere, the text says so.

Mount options are in [Appendix D](D-mount-options.md). Terms are in the glossary.

## I.1 How to read the sheets

| Row | Meaning |
|---|---|
| Purpose | What it was designed for |
| Structure | Main on-disk or in-memory objects |
| Allocation | How it finds space, and when |
| Crash consistency | What a power cut leaves behind |
| Integrity | Checksums and protection against tampering |
| Limits | Largest file and other limits, with the symbol that sets them |
| Tools | User space programs, not part of the kernel |
| Embedded use | When it fits a product |

The largest file is the value that the driver puts in `s_maxbytes`. `MAX_LFS_FILESIZE` is 8 EiB minus one byte on 64-bit machines, and 16 TiB with 4 KiB pages on 32-bit machines. A device or a server usually sets a smaller limit.

## I.2 What changed between 6.6 and 7.4

Directory listings of the releases, compared one with the next:

| Release | Added | Removed |
|---|---|---|
| 6.7 to 6.12 | bcachefs; `pidfs` (internal) | the old `ntfs` driver, with limited write support |
| 6.13 to 6.18 | `resctrl` moved from `arch/x86` to `fs/` | bcachefs, reiserfs, sysv |
| 6.19 to 7.0 | `nullfs` | |
| 7.1 | a new read-write `ntfs` driver | |
| 7.3 | `failfs` (internal) | efs, freevxfs |
| 7.4 | | bfs |

- **bcachefs** left the tree. `MAINTAINERS` still names it, with the state "Externally maintained" and the address of its own repository. There is no code for it in 7.4.
- **OpenZFS** was never in the tree. Its license (CDDL) and that of the kernel (GPL-2.0) are the usual reason given.
- **ntfs and ntfs3** are both present. They are independent drivers with different option names (sheets below).
- A volume of a removed type needs an older kernel, or a FUSE or user space tool, to copy the data out.

## I.3 Read-write filesystems for block devices

### ext4, ext3, ext2

| | |
|--|---------|
| Purpose | General purpose, the default choice of many distributions. One driver mounts the three formats |
| Structure | Block groups with bitmaps and inode tables, gathered by `flex_bg`. Files map through an extent tree whose root is in the inode; ext2 and ext3 use indirect blocks. Directories are hash trees |
| Allocation | Multiblock allocator (`mballoc.c`) with preallocation. Delayed allocation chooses blocks at writeback. `bigalloc` allocates clusters |
| Crash consistency | jbd2 journal of metadata. `data=ordered` writes data before the commit that references it. Fast commits log small changes for a cheaper `fsync()`. ext2 has no journal and needs `e2fsck` |
| Integrity | CRC32C on metadata and on the journal (`metadata_csum`). No checksum of data. fs-verity and fscrypt |
| Limits | File: 2^32 - 1 blocks, 16 TiB with 4 KiB blocks (`ext4_max_size()`). Volume: 48-bit block numbers, 1 EiB. Block: 1 KiB to 64 KiB. 65000 links (`EXT4_LINK_MAX`). Timestamps end in 2446 with 256-byte inodes, in 2038 with 128-byte inodes |
| Key options | `data=`, `commit=`, `errors=`, `journal_async_commit`, `max_dir_size_kb=` |
| Tools | e2fsprogs: `mke2fs`, `e2fsck`, `tune2fs`, `resize2fs`, `debugfs`, `e2image` |
| Strengths | Mature repair tools, small code for its features, online growth, casefold, single-block and `bigalloc` atomic writes |
| Weaknesses | Fixed number of inodes, no snapshots, no reflink, no data checksum, no online shrink |
| Embedded use | Data partition on eMMC, SD, UFS, and NVMe. Set `errors=remount-ro`, reserve no blocks (`-m 0`) on data volumes, and check the inode size for dates after 2038 |
| Source | `fs/ext4/`, `fs/jbd2/`, `Documentation/filesystems/ext4/` |

The separate `fs/ext2` driver still exists, marked deprecated in Kconfig. With `CONFIG_EXT4_USE_FOR_EXT2`, the ext4 driver registers the names `ext2` and `ext3`.

### XFS

| | |
|--|---------|
| Purpose | Large files, large volumes, and parallel I/O |
| Structure | Allocation groups, each with its own B+ trees for free space, inodes, reverse mapping, and reference counts. Extents in the inode, then in a B+ tree. Optional log and realtime devices |
| Allocation | Delayed allocation with speculative preallocation past the end of file. Inodes are allocated on demand. Realtime section, which can be a zoned device |
| Crash consistency | Write-ahead log of metadata changes with deferred operations. Data is not ordered with metadata in general, but new extents stay unwritten until the data is on disk |
| Integrity | CRC32C on all metadata of the V5 format, with owner and location. No checksum of data. Online check and repair (`fs/xfs/scrub/`) |
| Limits | File: `MAX_LFS_FILESIZE`. Block: 1 KiB to 64 KiB with CRC. Allocation group: 16 MiB to 1 TiB. 2^31 - 1 links (`XFS_MAXLINK`). Timestamps end in 2486 with `bigtime`, else in 2038 |
| Key options | `logbsize=`, `allocsize=`, `inode64`, `prjquota`, `max_atomic_write=` |
| Tools | xfsprogs: `mkfs.xfs`, `xfs_repair`, `xfs_growfs`, `xfs_info`, `xfs_scrub`; `xfsdump` |
| Strengths | Scales with CPUs and disks, reflink, blocks larger than a page, hardware and software atomic writes, project quota |
| Weaknesses | Shrinking is experimental and limited, minimum volume size, more memory and code than ext4 |
| Embedded use | Recorders, network storage, and gateways with large files. Rarely below a few gigabytes |
| Source | `fs/xfs/`, `Documentation/filesystems/xfs/` |

The V4 format is off by default in Kconfig and announced for removal in September 2030. Convert old volumes by copy.

### Btrfs

| | |
|--|---------|
| Purpose | Snapshots, checksums, and several devices in one filesystem |
| Structure | A forest of copy-on-write B-trees: root, chunk, extent, checksum, free space, and one tree for each subvolume. Chunks map logical addresses to devices |
| Allocation | Delayed allocation into extents of at most 128 MiB. Data, metadata, and system chunks have separate profiles: single, DUP, RAID0, 1, 1C3, 1C4, 10, 5, 6 |
| Crash consistency | Copy-on-write: a transaction becomes visible when the superblock names its new roots. A log tree makes `fsync()` cheap between commits |
| Integrity | Checksum of data and metadata: CRC32C, xxHash64, SHA-256, or BLAKE2b. Repair from another copy when the profile has one. `scrub` reads everything. fs-verity |
| Limits | File: `MAX_LFS_FILESIZE`. Block: 4 KiB up to the page size; larger only with `CONFIG_BTRFS_EXPERIMENTAL`. Tree depth: 8. 65535 links |
| Key options | `compress=`, `subvol=`, `commit=`, `discard=`, `rescue=` |
| Tools | btrfs-progs: `mkfs.btrfs`, `btrfs subvolume`, `send`, `receive`, `scrub`, `balance`, `check` |
| Strengths | Instant snapshots and clones, incremental `send`, compression, online growth, shrinkage, and device changes, detection of silent corruption |
| Weaknesses | Fragmentation of files that applications overwrite, free space hard to predict near full, large code. The Btrfs manual advises against RAID5 and RAID6 in production |
| Embedded use | Gateways and devices that update with snapshots. Watch the metadata writes on cheap flash, and keep free space |
| Source | `fs/btrfs/` |

`nodatacow` or `chattr +C` suits databases, but turns off checksums and compression for those files.

### F2FS

| | |
|--|---------|
| Purpose | Flash behind a translation layer: eMMC, UFS, SD, SSD |
| Structure | Superblock, checkpoint, segment information table (SIT), node address table (NAT), segment summary area (SSA), and a main area of 2 MiB segments. The NAT gives nodes a stable ID |
| Allocation | Log-structured, with up to six open logs by temperature. Space is reserved at `write()` and chosen at writeback. Garbage collection frees segments. In-place updates when space is short |
| Crash consistency | Two alternating checkpoints. Roll-forward recovery replays files that `fsync()` wrote after the last checkpoint |
| Integrity | CRC of checkpoints; optional checksum of inodes and of the superblock. No checksum of data. fs-verity and fscrypt |
| Limits | File: about 3.9 TiB with 4 KiB blocks (`max_file_blocks()`). The block size equals the page size: a volume made for 4 KiB pages does not mount on a kernel with 16 KiB pages |
| Key options | `fsync_mode=`, `background_gc=`, `errors=`, `compress_algorithm=`, `checkpoint=disable` |
| Tools | f2fs-tools: `mkfs.f2fs`, `fsck.f2fs`, `sload.f2fs`, `resize.f2fs`, `defrag.f2fs`, `f2fs_io` |
| Strengths | Random writes become sequential, cheap `fsync()`, compression, casefold, zoned devices, its own atomic write ioctls for databases |
| Weaknesses | Garbage collection latency when full, metadata overhead on small volumes, large folios only for immutable files, `errors=continue` by default |
| Embedded use | Data partition with many small writes. Keep 10 to 20% free. Online shrink works; growth is offline |
| Source | `fs/f2fs/`, `Documentation/filesystems/f2fs.rst` |

Compression in F2FS reduces writes. The saved space returns to the user only after the ioctl `F2FS_IOC_RELEASE_COMPRESS_BLOCKS`, and the file then refuses writes until the reverse ioctl reserves the blocks again.

### Minor block filesystems

| Type | Origin and purpose | State of the driver | Limits and notes |
|---|---|---|---|
| `nilfs2` | Log-structured, with a continuous series of checkpoints that become snapshots | Read-write. CRC on logs. No extended attributes, access control lists, or quota | 32000 links. A user space daemon cleans segments. nilfs-utils |
| `jfs` | IBM journaling filesystem for AIX and OS/2 | Read-write, metadata journal, "Odd Fixes" | Block size times 2^40, capped by the VFS. Timestamps end in 2106. jfsutils |
| `zonefs` | One file for each zone of a zoned device | Sequential zones accept direct appends only | Not a general filesystem: no names, no directories of your own. zonefs-tools |
| `minix` | First filesystem of Linux, for teaching | Read-write, no journal | 250 links in V1, 65530 in V2 and V3. Timestamps end in 2106 |
| `ufs` | BSD and Solaris | Read-only by default; writing is an experimental Kconfig option | UFS1 timestamps end in 2038 |
| `affs` | Amiga | Read-write, "Odd Fixes" | One-second or coarser timestamps |
| `adfs` | Acorn RISC OS | Read-only by default; writing is a separate Kconfig option marked dangerous | |
| `befs` | BeOS | Read-only | |
| `hpfs` | OS/2 | Read-write, case-insensitive | |
| `omfs` | Rio Karma player, ReplayTV | Read-write | File below 4 GiB |
| `qnx4` | QNX 4 | Read-only | Timestamps end in 2106 |
| `qnx6` | QNX 6 | Read-only, orphan in `MAINTAINERS` | Timestamps end in 2106 |

::: embedded
`qnx4` and `qnx6` help to migrate an old product: mount the volume, copy the data, and stop there. None of the drivers in this table should hold new data, except `nilfs2` and `zonefs` for their special purposes.
:::

## I.4 Filesystems for raw flash

### UBIFS

| | |
|--|---------|
| Purpose | Read-write filesystem for raw NAND and large NOR, above UBI |
| Structure | Superblock, master node (two copies), log, LEB properties tree, orphan area, and a main area with index and data nodes. The index is a wandering tree stored on flash |
| Allocation | Out of place, in logical erase blocks. A budget reserves the worst case at `write()`. Garbage collection copies live nodes. UBI spreads wear |
| Crash consistency | Journal with write buffers. Mount replays it; the commit writes the index. No separate check program is needed |
| Integrity | CRC32 on every node; the check of data nodes on read is off by default (`chk_data_crc`). Optional authentication with a keyed hash. fscrypt |
| Limits | File: 2 TiB (`key_max_inode_size()`: 2^29 blocks of 4 KiB). Name: 255. LEB: 15 KiB or more |
| Key options | `compr=`, `chk_data_crc`, `bulk_read`, `assert=`, `auth_key=` |
| Tools | mtd-utils: `ubiformat`, `ubiattach`, `ubimkvol`, `mkfs.ubifs`, `ubinize`, `mount.ubifs` |
| Strengths | Write-back cache, compression, fast mount because the index is on flash, tolerance to power cuts |
| Weaknesses | Raw flash only, no access control lists, no NFS export, `df` is an estimate, UBI attach time grows with the size of the flash |
| Embedded use | The default for raw NAND above some tens of megabytes. Enable UBI fastmap if the attach time matters |
| Source | `fs/ubifs/`, `drivers/mtd/ubi/` |

### JFFS2

| | |
|--|---------|
| Purpose | Read-write filesystem for small NOR and NAND, directly on MTD |
| Structure | A log of nodes in erase blocks. There is no index on flash: mount rebuilds it in RAM |
| Allocation | Sequential log. A thread erases blocks and moves live nodes, with occasional choice of a clean block to spread wear |
| Crash consistency | Each node has a version and CRCs. After a crash, the newest valid node wins |
| Integrity | CRC32 on node headers and data |
| Limits | File below 4 GiB, name of 254 bytes, timestamps end in 2106 |
| Key options | `compr=`, `rp_size=` |
| Tools | mtd-utils: `mkfs.jffs2`, `flash_erase`, `sumtool` |
| Strengths | Small, no layer below, works on tiny partitions |
| Weaknesses | Mount time and RAM grow with the flash size, unless summary nodes help; write-through; state "Odd Fixes" |
| Embedded use | Configuration partition of a few megabytes on SPI NOR |
| Source | `fs/jffs2/` |

::: warning
UBIFS and JFFS2 do not replace each other above or below a translation layer. Never put them on eMMC, SD, or USB sticks. In the other direction, never put ext4 or FAT on raw NAND through `mtdblock`: nothing would manage wear and bad blocks.
:::

## I.5 Read-only image filesystems

### EROFS

| | |
|--|---------|
| Purpose | Read-only images with fast random reads: root filesystems, containers, applications |
| Structure | Superblock at offset 1024. Metadata and data share the block address space. Inodes of 32 or 64 bytes in 32-byte slots, small tails inline. Optional extra devices for data |
| Allocation | At image creation. Compression with fixed-size output: a physical cluster of 4 KiB or more holds a variable amount of data. Optional deduplication and shared fragments |
| Crash consistency | None needed: nothing writes |
| Integrity | CRC32C of the superblock. Combine with dm-verity for the contents |
| Limits | File: `MAX_LFS_FILESIZE` in the driver. Volume: 2^48 blocks with the 48-bit layout. Block size: 512 bytes up to the page size |
| Key options | `cache_strategy=`, `source=`, `fsoffset=`, `dax` |
| Tools | erofs-utils: `mkfs.erofs`, `fsck.erofs`, `dump.erofs`, `erofsfuse` |
| Strengths | A small read costs little, decompression in place, large folios, direct access to uncompressed files, mount from a regular file, LZ4, LZMA, DEFLATE, and Zstandard |
| Weaknesses | Images are often larger than SquashFS images with the same algorithm. Choose the page size of the target before you choose the block size |
| Embedded use | Root filesystem of a product with A/B updates, together with dm-verity |
| Source | `fs/erofs/`, `Documentation/filesystems/erofs.rst` |

### SquashFS

| | |
|--|---------|
| Purpose | Smallest read-only images: firmware, live systems, packages |
| Structure | Superblock, compressor options, data blocks, fragments, inode table, directory table, then fragment, export, ID, and attribute tables. Metadata is compressed in 8 KiB blocks |
| Allocation | At image creation. Blocks of 4 KiB to 1 MiB of data (128 KiB by default) become compressed blocks of variable size. Tails share fragment blocks. Duplicate files are stored once |
| Crash consistency | None needed |
| Integrity | No checksum. Combine with dm-verity |
| Limits | File: `MAX_LFS_FILESIZE` in the driver. Timestamps end in 2106. No access control lists |
| Key options | `threads=`, `errors=` |
| Tools | squashfs-tools: `mksquashfs`, `unsquashfs`, `sqfstar` |
| Strengths | High compression, five algorithms (zlib, LZ4, LZO, XZ, Zstandard), mature, small driver, NFS export |
| Weaknesses | A small random read decompresses a whole block; the fragment cache is small (3 entries by default); no large folios |
| Embedded use | Flash is the constraint and reads are sequential. Try `-b 32K` or `-b 64K` if random reads dominate |
| Source | `fs/squashfs/`, `Documentation/filesystems/squashfs.rst` |

### Other image formats

| Type | Purpose | Limits and notes |
|---|---|---|
| `cramfs` | Compressed ROM filesystem, zlib in 4 KiB pages | Volume of 256 MiB, files of 16 MiB, no timestamps, no hard links, IDs truncated. It can map uncompressed files directly from memory-mapped flash, for execute-in-place without RAM |
| `romfs` | Smallest driver, no compression | Files below 4 GiB, no timestamps, no permissions. Runs from a block device or MTD. Used on systems without an MMU |
| `iso9660` | CD-ROM, with Rock Ridge, Joliet, and zisofs extensions | Read-only. File limit of 8 TiB in the driver. Boot media and installation images |

## I.6 Exchange formats

### FAT: vfat and msdos

| | |
|--|---------|
| Purpose | Exchange with every other system, and the EFI system partition |
| Structure | Boot sector, one or two file allocation tables (FAT12, FAT16, FAT32), root directory, clusters. The table links the clusters of each file |
| Allocation | Next free cluster in the table |
| Crash consistency | None. A dirty flag tells that the volume was not unmounted. Lost clusters and cross-links need `fsck.fat` |
| Integrity | None |
| Limits | File: 4 GiB - 1. Directory: 65536 entries of 32 bytes. FAT32: 0x0FFFFFF6 clusters (`MAX_FAT32`). Timestamps end in 2107, with a resolution of 2 seconds for modification |
| Key options | `utf8`, `flush`, `errors=`, `uid=`, `umask=` |
| Tools | dosfstools: `mkfs.fat`, `fsck.fat`; mtools works without a mount |
| Strengths | Read by firmware, cameras, and every desktop system |
| Weaknesses | No owner, no mode, no links, no journal |
| Embedded use | Boot partition and removable media. Mount the boot partition read-only, and write updates with a temporary name, `fsync()`, then rename |
| Source | `fs/fat/` |

### exFAT

| | |
|--|---------|
| Purpose | Exchange of large files on SDXC cards and USB disks |
| Structure | Boot region with a checksum, a file allocation table for fragmented files, an allocation bitmap, an up-case table, and entry sets in directories |
| Allocation | Bitmap. Contiguous files skip the table |
| Crash consistency | None. The volume dirty flag is the only trace of an unclean unmount |
| Integrity | Checksum of the boot region and of each directory entry set. No checksum of data |
| Limits | File: limited by the cluster count (`EXFAT_MAX_NUM_CLUSTER`) and by the VFS. Cluster up to 32 MiB. Timestamps end in 2107 |
| Key options | `errors=`, `discard`, `sys_tz`, `iocharset=` |
| Tools | exfatprogs: `mkfs.exfat`, `fsck.exfat`, `tune.exfat` |
| Strengths | No 4 GiB limit, simple driver |
| Weaknesses | Same absence of ownership and journal as FAT |
| Embedded use | Removable media with video. Do not store the state of the device on it |
| Source | `fs/exfat/` |

### NTFS: ntfs and ntfs3

| | |
|--|---------|
| Purpose | Volumes shared with Windows |
| Structure | Everything is a file: the master file table holds a record for each file, with its attributes. Small data stays in the record, larger data in runs of clusters. Directories are B+ trees |
| Allocation | `$Bitmap`. `ntfs` uses iomap and delayed allocation; `ntfs3` has a `delalloc` option |
| Crash consistency | Windows logs metadata in `$LogFile`. `ntfs3` replays it at mount (`fslog.c`). `ntfs` checks the log and empties it before it writes, with no journal of its own (`logfile.c`) |
| Integrity | Update sequence numbers detect torn records. No checksum of data |
| Limits | File: `MAX_LFS_FILESIZE` for `ntfs`; 2^32 - 1 clusters for `ntfs3` unless built with 64-bit clusters. Timestamps in units of 100 ns |
| Key options | `ntfs`: `errors=`, `symlink=`, `streams_interface=`. `ntfs3`: `force`, `prealloc`, `ads`, `ugm` |
| Tools | ntfsprogs-plus (named by the documentation of `ntfs`), ntfs-3g tools |
| Strengths | Read and write in the kernel, compressed files, alternate streams |
| Weaknesses | Two drivers to choose from, Windows permissions are not enforced, hibernated volumes are unsafe to write |
| Embedded use | Import and export with a desktop. Mount read-only unless the product must write |
| Source | `fs/ntfs/`, `fs/ntfs3/` |

Both drivers are maintained: `ntfs` with the state "Maintained", `ntfs3` "Supported". When the configuration enables `ntfs`, `ntfs3` can only be a module.

### Other exchange formats

| Type | Purpose | State and notes |
|---|---|---|
| `udf` | DVD, Blu-ray, and removable disks | Read-write on rewritable media, read-only for some versions. File limit of 2^42 bytes (`UDF_MAX_FILESIZE`). Tools: udftools |
| `hfs` | Mac OS until 8.1 | Read-write. Names of 31 characters. File below 2 GiB, the VFS default (`MAX_NON_LFS`) |
| `hfsplus` | Mac OS X until APFS | Read-write, but a volume with a journal mounts read-only unless you pass `force` |

APFS has no driver in the tree.

## I.7 Memory filesystems

### tmpfs

| | |
|--|---------|
| Purpose | Temporary files in memory, POSIX shared memory, and `memfd_create()` |
| Structure | The page cache is the storage. Inodes and dentries stay pinned. Pages can go to swap |
| Allocation | One folio at a time, or huge folios with `huge=`. Accounted against `size=` and the memory control group |
| Crash consistency | Contents disappear at unmount or reboot |
| Integrity | None. fs-verity and fscrypt do not apply |
| Limits | `MAX_LFS_FILESIZE`; in practice `size=` (half of the RAM by default) and `nr_inodes=` |
| Key options | `size=`, `nr_inodes=`, `noswap`, `huge=`, `casefold` |
| Tools | None needed |
| Strengths | No wear, extended attributes, access control lists, quota, casefold, idmapped mounts, NFS export |
| Weaknesses | Every byte costs RAM. Without swap, the kernel cannot reclaim it |
| Embedded use | `/run`, `/tmp`, volatile overlay layers. Always set `size=` |
| Source | `mm/shmem.c`, `Documentation/filesystems/tmpfs.rst` |

### Other memory filesystems

| Type | Purpose | Notes |
|---|---|---|
| `ramfs` | The page cache with a namespace | No limit at all: a runaway writer takes all memory. Only option: `mode=` |
| `rootfs` | First root of the system, where the initramfs is unpacked | tmpfs or ramfs, chosen at boot (`init/do_mounts.c`). It cannot be unmounted |
| `devtmpfs` | Device nodes, created by the driver core | A tmpfs with a kernel thread that creates the nodes (`drivers/base/devtmpfs.c`) |
| `hugetlbfs` | Files backed by reserved huge pages | Options `pagesize=`, `size=`, `min_size=`, `nr_inodes=`, `mode=`, `uid=`, `gid=`. No `write()`: use `mmap()` |
| `nullfs` | An empty directory that never changes | Added between 6.18 and 7.0. All holders share one inode. Not writable, no file locks |

## I.8 Stacked filesystems

### overlayfs

| | |
|--|---------|
| Purpose | One writable view over read-only layers: containers and read-only root filesystems |
| Structure | An upper layer, a work directory, up to 500 lower layers (`OVL_MAX_STACK`), and data-only layers. Extended attributes record opaque directories, redirects, and origins |
| Allocation | In the upper filesystem. The first open for writing copies the whole file, or clones it when source and destination share a filesystem with reflink |
| Crash consistency | That of the upper filesystem, with `fsync()` of each copied file before the rename. `fsync=strict` also synchronizes directories |
| Integrity | `verity=require` checks lower files against a stored fs-verity digest |
| Limits | Two levels of stacking (`FILESYSTEM_MAX_STACK_DEPTH`). The upper layer needs `d_type`, extended attributes, and `RENAME_WHITEOUT`, and cannot be a network filesystem |
| Key options | `lowerdir=`, `upperdir=`, `workdir=`, `metacopy=`, `redirect_dir=`, `fsync=` |
| Tools | None, or the container engine |
| Strengths | Read-only root with local changes, factory reset by emptying one directory, unprivileged mounts |
| Weaknesses | A write to a large lower file costs a full copy. A descriptor opened read-only before copy-up still shows the lower file. `st_ino` can change without `xino` |
| Embedded use | EROFS below, ext4 or tmpfs above |
| Source | `fs/overlayfs/`, `Documentation/filesystems/overlayfs.rst` |

### eCryptfs

Encrypts each file and stores its metadata in the header of the lower file. State "Odd Fixes". Prefer fscrypt (ext4, F2FS, UBIFS, Ceph) for files, or dm-crypt for a whole device. Source: `fs/ecryptfs/`.

## I.9 Network, shared, and cluster filesystems

### NFS client: nfs and nfs4

| | |
|--|---------|
| Purpose | POSIX files from a server, versions 2, 3, 4.0, 4.1, and 4.2 |
| Structure | Remote procedure calls on TCP, UDP, or RDMA. Version 4 is stateful: open, lock, and delegation state with leases |
| Allocation | On the server. Version 4.2 adds `fallocate()`, server-side copy, and clone |
| Crash consistency | Unstable writes, then COMMIT. The client sends the data again if the server restarted |
| Integrity | `sec=krb5i` or `krb5p`, or TLS with `xprtsec=`. On the disk of the server: whatever the server provides |
| Limits | `MAX_LFS_FILESIZE`. Requests of 1 MiB at most. Timestamps end in 2106 for versions 2 and 3 |
| Key options | `vers=`, `hard`, `nconnect=`, `actimeo=`, `lookupcache=`, `xprtsec=` |
| Tools | nfs-utils: `mount.nfs`, `nfsstat`, `mountstats`, `rpc.gssd` |
| Strengths | Mature, large folios, uncached buffered I/O, parallel NFS layouts, network root filesystem |
| Weaknesses | Close-to-open consistency only, `hard` mounts block without a server, no local file change events |
| Embedded use | Root filesystem during development, central storage |
| Source | `fs/nfs/`, `net/sunrpc/`; server in `fs/nfsd/` |

### SMB client: cifs and smb3

| | |
|--|---------|
| Purpose | Shares from Windows, Samba, NAS devices, and `ksmbd` |
| Structure | SMB 2.1 to 3.1.1 over TCP or RDMA. Leases control the cache. One session can use several channels |
| Allocation | On the server. Clone and server-side copy when the server has them |
| Crash consistency | Persistent handles survive a server failover when both sides support them |
| Integrity | Signature with `sign`, encryption with `seal` |
| Limits | `MAX_LFS_FILESIZE`. Timestamps in units of 100 ns |
| Key options | `vers=`, `cache=`, `uid=`, `file_mode=`, `multichannel`, `hard` |
| Tools | cifs-utils: `mount.cifs`, `cifs.upcall`, `smbinfo` |
| Strengths | Works with the servers that offices have, large folios, Kerberos |
| Weaknesses | `soft` by default, POSIX semantics depend on the server, SMB1 is insecure |
| Embedded use | Export of logs or recordings to a customer network |
| Source | `fs/smb/client/`; server in `fs/smb/server/` |

### Ceph

| | |
|--|---------|
| Purpose | Distributed filesystem with replicated storage nodes |
| Structure | Metadata servers for the namespace, object storage nodes for data. The client computes object locations. Capabilities control the cache |
| Allocation | Files are striped over objects |
| Crash consistency | Replication and the journals of the servers |
| Integrity | Checksums on the wire and on the servers. fscrypt on the client |
| Limits | `MAX_LFS_FILESIZE`. No large folios in the client in 7.4 |
| Key options | `mds_namespace=`, `rasize=`, `recover_session=`, `rbytes` |
| Tools | `mount.ceph`, `cephfs-shell` |
| Strengths | No single point of failure, snapshot of any directory, directory quotas |
| Weaknesses | Needs a cluster and memory |
| Embedded use | Gateway near a data center. Rare on a device |
| Source | `fs/ceph/`, `net/ceph/` |

### 9p and virtiofs

| | 9p | virtiofs |
|---|---|---|
| Purpose | Plan 9 protocol, mostly a folder shared with a virtual machine | Host folder in a guest, with the FUSE protocol over virtio |
| Transport | virtio, TCP, Unix socket, RDMA, Xen | virtio queues; optional shared memory window for DAX |
| Cache | None by default; `loose` and `fscache` for exclusive use | Policies of the FUSE server; DAX maps host pages |
| Consistency | Each operation goes to the server with `cache=none` | Depends on the timeouts of the server |
| Weaknesses | One round trip for each operation, small default message | Needs `virtiofsd` on the host |
| Embedded use | Development in QEMU (the labs of this course use it) | The same, faster with DAX and with several queues |
| Source | `fs/9p/`, `net/9p/` | `fs/fuse/virtio_fs.c`, `fs/fuse/dax.c` |

### FUSE: fuse and fuseblk

| | |
|--|---------|
| Purpose | Filesystems in user space |
| Structure | The kernel turns VFS operations into messages on `/dev/fuse`, or on io_uring queues. Protocol 7.47 in Linux 7.4 |
| Allocation | In the server |
| Crash consistency | That of the server. A dead server gives ENOTCONN |
| Integrity | That of the server |
| Limits | `MAX_LFS_FILESIZE`. Request size negotiated in `FUSE_INIT` |
| Key options | `allow_other`, `default_permissions`, `max_read=` |
| Tools | libfuse 3, `fusermount3`; `fusectl` in `/sys/fs/fuse/connections` |
| Strengths | A bug does not crash the kernel, any language, passthrough to a backing file |
| Weaknesses | Context switches, a slow server blocks its callers |
| Embedded use | Special formats, adapters, prototypes (modules 16 to 18) |
| Source | `fs/fuse/`, `Documentation/filesystems/fuse/` |

`fuseblk` is the same type for a server that works on a block device.

### Other network and cluster types

| Type | Purpose | Notes |
|---|---|---|
| `afs` | Andrew File System: cells, volumes, callbacks | Kconfig still calls it experimental; "Supported" |
| `coda` | Disconnected operation with a user space cache manager | The kernel part passes requests to `venus`; "Maintained" |
| `pvfs2` | OrangeFS, a parallel filesystem for clusters | Needs a client daemon in user space |
| `gfs2`, `gfs2meta` | Symmetric cluster on a shared block device | Journal for each node, locks through DLM or `lock_nolock` for one node. Grows online |
| `ocfs2`, `ocfs2_dlmfs` | Shared block device, with reflink | Journal for each node (jbd2), metadata checksums; its lock manager has its own small filesystem |
| `vboxsf` | Shared folders of VirtualBox | Guest side only |
| `hostfs` | Host files in User-Mode Linux | Only with `ARCH=um` |

::: warning
A shared disk does not make a filesystem shareable. Two machines that mount the same ext4 or XFS volume read-write destroy it. Use a cluster filesystem, or one server and a network protocol.
:::

## I.10 Pseudo filesystems

These types have no storage: a read runs kernel code. Most libraries of the kernel for them are `fs/kernfs/` (sysfs, cgroup) and `fs/libfs.c` (the simple ones).

### procfs

| | |
|--|---------|
| Purpose | Processes, and kernel state that has no better place |
| Structure | A tree of `struct proc_dir_entry` for static files, and entries built at lookup for each process |
| Allocation | None. Inodes and dentries exist while someone uses them |
| Consistency | `seq_file` gives a consistent record, not a consistent file: two reads can see two states |
| Limits | One instance for each mount, bound to a PID namespace |
| Key options | `hidepid=`, `gid=`, `subset=pid`, `pidns=` (path or file descriptor of a PID namespace) |
| Strengths | Text, works with a shell, available everywhere |
| Weaknesses | Formats are ABI for ever, parsing costs CPU time |
| Embedded use | Required by `ps`, `mount`, and the C library. Use `hidepid=` on multi-user products |
| Source | `fs/proc/`, `Documentation/filesystems/proc.rst` |

### sysfs

| | |
|--|---------|
| Purpose | The device model: devices, drivers, buses, and their attributes |
| Structure | kernfs nodes that mirror `struct kobject`. One value for each file |
| Allocation | kernfs nodes stay in memory; inodes come at lookup |
| Consistency | Each attribute is atomic. No transaction over several files |
| Limits | An attribute fits in one page; binary attributes have their own size |
| Key options | None |
| Strengths | Regular structure, `poll()` on attributes, network namespace support |
| Weaknesses | One system call sequence for each value |
| Embedded use | Required by udev, by `lsblk`, and by most hardware configuration |
| Source | `fs/sysfs/`, `fs/kernfs/`, `Documentation/filesystems/sysfs.rst` |

### Other mountable pseudo filesystems

| Type | Usual place | Purpose | Source |
|---|---|---|---|
| `cgroup2` | `/sys/fs/cgroup` | Control groups, one hierarchy | `kernel/cgroup/` |
| `cgroup`, `cpuset` | legacy | Control groups version 1 | `kernel/cgroup/` |
| `debugfs` | `/sys/kernel/debug` | Debugging files without ABI promise. Do not ship it mounted | `fs/debugfs/` |
| `tracefs` | `/sys/kernel/tracing` | ftrace control and trace buffers | `fs/tracefs/` |
| `configfs` | `/sys/kernel/config` | User space creates kernel objects with `mkdir` (USB gadget, targets) | `fs/configfs/` |
| `securityfs` | `/sys/kernel/security` | Files of security modules, IMA | `security/inode.c` |
| `selinuxfs`, `smackfs` | `/sys/fs/selinux`, `/sys/fs/smackfs` | Policy of SELinux and of Smack | `security/` |
| `bpf` | `/sys/fs/bpf` | Pins BPF objects to names | `kernel/bpf/inode.c` |
| `devpts` | `/dev/pts` | Pseudo-terminals, one instance for each mount | `fs/devpts/` |
| `mqueue` | `/dev/mqueue` | POSIX message queues | `ipc/mqueue.c` |
| `pstore` | `/sys/fs/pstore` | Crash logs that survive a reboot, from RAM, flash, or firmware | `fs/pstore/` |
| `efivarfs` | `/sys/firmware/efi/efivars` | EFI variables. A deletion can make a board unbootable | `fs/efivarfs/` |
| `resctrl` | `/sys/fs/resctrl` | Cache and memory bandwidth allocation | `fs/resctrl/` |
| `binfmt_misc` | `/proc/sys/fs/binfmt_misc` | Interpreters for foreign executables | `fs/binfmt_misc.c` |
| `autofs` | anywhere | Mount on access, with systemd or automount | `fs/autofs/` |
| `fusectl` | `/sys/fs/fuse/connections` | Abort and inspect FUSE connections | `fs/fuse/control.c` |
| `nfsd` | `/proc/fs/nfsd` | Control of the NFS server | `fs/nfsd/nfsctl.c` |
| `rpc_pipefs` | `/run/rpc_pipefs` | Upcalls of the RPC layer | `net/sunrpc/rpc_pipe.c` |
| `functionfs`, `gadgetfs` | anywhere | USB functions in user space | `drivers/usb/gadget/` |
| `binder` | `/dev/binderfs` | Android binder devices. In Rust in 7.4 (`rust_binderfs.c`) | `drivers/android/binder/` |
| `xenfs` | `/proc/xen` | Xen control files | `drivers/xen/xenfs/` |
| `openpromfs` | `/proc/openprom` | Firmware device tree, SPARC only | `fs/openpromfs/` |
| `s390_hypfs` | `/sys/hypervisor/s390` | Hypervisor data, s390 only | `arch/s390/hypfs/` |
| `spufs` | `/spu` | Cell processor units, PowerPC only, orphan | `arch/powerpc/platforms/cell/spufs/` |

::: embedded
`pstore` with the `ramoops` back end keeps the last kernel log in reserved RAM. It costs a few hundred kilobytes, and it is often the only trace of a field failure.
:::

### Internal types

User space cannot mount these. The kernel mounts one instance with `kern_mount()`, so that sockets, pipes, and other objects have an inode and a superblock.

| Type | Holds | Source |
|---|---|---|
| `bdev` | Inodes of block devices, and their page cache | `block/bdev.c` |
| `sockfs`, `pipefs` | Sockets and pipes. Both are registered, so `/proc/filesystems` lists them | `net/socket.c`, `fs/pipe.c` |
| `anon_inodefs` | One shared inode for epoll, eventfd, and other descriptors | `fs/anon_inodes.c` |
| `nsfs`, `pidfs` | Namespaces and processes as files | `fs/nsfs.c`, `fs/pidfs.c` |
| `failfs` | Nothing: every operation fails with EOPNOTSUPP. `fchdir()` and `fchroot()` reach it with `FD_FAILFS_ROOT` | `fs/failfs.c` |
| `dax`, `dmabuf`, `aio`, `secretmem` | DAX devices, shared buffers, AIO rings, secret memory | `drivers/`, `fs/aio.c`, `mm/secretmem.c` |
| `pseudo_erofs`, page cache sharing | Anonymous inodes that share folios | `fs/erofs/ishare.c` |
| `apparmorfs` | AppArmor policy files, reached through links in securityfs | `security/apparmor/apparmorfs.c` |
| `guest_memfd` | Private memory of KVM guests | `virt/kvm/guest_memfd.c` |
| `iomem` | One inode whose mapping covers `/dev/mem`, so that a driver can revoke user mappings of its registers | `kernel/resource.c` |
| `drm`, `vfio`, `kfd`, and similar | Inodes of driver files | `drivers/` |

KUnit tests register a few more types (`ext4_*_test`, `btrfs_test_fs`) in test builds.

## I.11 Matrix: features for data

✓ yes · – no · the notes below explain the letters. n/a does not apply to a read-only format.

| Filesystem | Extents | Delayed allocation | Reflink | Snapshots | Compression | Checksum metadata | Checksum data |
|---|---|---|---|---|---|---|---|
| ext4 | ✓ | ✓ | – | – | – | ✓ | – |
| ext2 | – | – | – | – | – | – | – |
| XFS | ✓ | ✓ | ✓ | – | – | ✓ | – |
| Btrfs | ✓ | ✓ | ✓ | ✓ | zlib, LZO, zstd | ✓ | ✓ |
| F2FS | a | a | – | – | LZO, LZ4, zstd | part | – |
| NILFS2 | – | – | – | ✓ | – | ✓ (log) | ✓ (log) |
| JFS | ✓ | – | – | – | – | – | – |
| OCFS2 | ✓ | – | ✓ | b | – | ✓ option | – |
| GFS2 | – | – | – | – | – | log only | – |
| UBIFS | – | ✓ (budget) | – | – | LZO, zlib, zstd | ✓ | ✓ c |
| JFFS2 | – | – | – | – | LZO, zlib | ✓ | ✓ |
| EROFS | ✓ | n/a | n/a | n/a | LZ4, LZMA, DEFLATE, zstd | superblock | – |
| SquashFS | – | n/a | n/a | n/a | zlib, LZ4, LZO, XZ, zstd | – | – |
| FAT, exFAT | – | – | – | – | – | exFAT: part | – |
| ntfs | ✓ | ✓ | – | – | LZNT; read WOF | sequence | – |
| ntfs3 | ✓ | option | – | – | LZNT; read LZX | sequence | – |
| tmpfs | – | – | – | – | – | – | – |
| overlayfs | layer | layer | layer | – | layer | layer | verity |
| NFS, SMB | server | server | server | server | server | server | server |
| Ceph | server | server | – | ✓ | server | server | server |

- **a** F2FS keeps block addresses in nodes, with an extent cache in memory. It reserves a block at `write()` and picks the address at writeback, which has the effect of delayed allocation.
- **b** OCFS2 clones single files with its reflink ioctl, not a tree.
- **c** The check of data on read is off by default (`chk_data_crc`).

## I.12 Matrix: security, names, and quotas

| Filesystem | fscrypt | fs-verity | xattr | POSIX ACL | Casefold | Quota | Project quota | Idmapped mounts |
|---|---|---|---|---|---|---|---|---|
| ext4 | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| ext2 | – | – | ✓ | ✓ | – | ✓ | – | – |
| XFS | – | – | ✓ | ✓ | ASCII, deprecated | ✓ | ✓ | ✓ |
| Btrfs | – | ✓ | ✓ | ✓ | – | qgroups | – | ✓ |
| F2FS | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| UBIFS | ✓ | – | ✓ | – | – | – | – | – |
| JFFS2 | – | – | ✓ | ✓ | – | – | – | – |
| JFS | – | – | ✓ | ✓ | OS/2 volumes | ✓ | – | – |
| GFS2 | – | – | ✓ | ✓ | – | ✓ | – | – |
| OCFS2 | – | – | ✓ | ✓ | – | ✓ | – | – |
| NILFS2 | – | – | – | – | – | – | – | – |
| EROFS | – | – | ✓ | ✓ | – | n/a | n/a | ✓ |
| SquashFS | – | – | ✓ | – | – | n/a | n/a | ✓ |
| FAT, exFAT | – | – | – | – | always | – | – | ✓ |
| ntfs, ntfs3 | – | – | ✓ | ✓ | option | – | – | ✓ |
| tmpfs | – | – | ✓ | ✓ | ✓ | ✓ | – | ✓ |
| overlayfs | – | checks | ✓ | ✓ | follows layers | – | – | ✓ |
| NFS | – | – | ✓ (4.2) | ✓ (v3) | server | server | – | – |
| SMB | – | – | ✓ | ✓ | `nocase` | server | – | – |
| Ceph | ✓ | – | ✓ | ✓ | – | directory | – | ✓ |
| 9p | – | – | ✓ | option | – | server | – | – |
| FUSE | – | – | ✓ | ✓ | – | server | – | server flag |

The column for idmapped mounts lists the types with `FS_ALLOW_IDMAP`. For FUSE and virtiofs, the server must also accept it in `FUSE_INIT`.

fscrypt encrypts the contents and names of the directories that you choose, but not the metadata. fs-verity makes single files read-only and verifies them on each read. For whole devices, dm-crypt and dm-verity work below any block filesystem.

## I.13 Matrix: I/O path (verification item V09)

Source: calls to `mapping_set_large_folios()`, `mapping_set_folio_min_order()`, and `mapping_set_folio_order_range()`; `FS_LBS`; `FMODE_CAN_ATOMIC_WRITE` and `generic_fill_statx_atomic_writes()`; `FOP_DONTCACHE`; `S_DAX`.

| Filesystem | Large folios | Block larger than page | Atomic write (`RWF_ATOMIC`) | Uncached (`RWF_DONTCACHE`) | DAX | iomap |
|---|---|---|---|---|---|---|
| ext4 | ✓ a | ✓ a, up to 64 KiB | ✓ hardware b | ✓ | ✓ | ✓ |
| XFS | ✓ | ✓, up to 64 KiB | ✓ hardware and software c | ✓ | ✓ | ✓ |
| Btrfs | ✓ | experimental | – | – | – | direct I/O |
| F2FS | immutable files only d | – | own ioctl | – | – | direct I/O |
| ext2 | – | – | – | – | – | direct I/O |
| EROFS | ✓ | – | n/a | – | ✓ | ✓ |
| zonefs | ✓ | – | – | – | – | ✓ |
| exFAT | – | – | – | – | – | ✓ |
| ntfs, ntfs3 | – | – | – | – | – | ✓ |
| FAT, SquashFS, UBIFS, JFFS2 | – | – | – | – | – | – |
| GFS2 | – | – | – | – | – | ✓ |
| tmpfs | ✓ | – | – | – | – | – |
| NFS | ✓ | – | – | ✓ | – | – |
| SMB, AFS | ✓ | – | – | – | – | – (netfs) |
| Ceph, 9p | – | – | – | – | – | – (netfs) |
| FUSE, virtiofs | ✓ e | – | – | – | virtiofs, extent maps | ✓ |
| overlayfs | layer | layer | – f | – | – | – |

- **a** ext4 turns large folios off for the whole filesystem with the `encrypt` feature, and for files with `data=journal`. The largest folio is 2048 blocks. Blocks larger than a page need large folios (`ext4_set_inode_mapping_order()`, `ext4_check_large_folio()`).
- **b** Direct I/O on files with extents. The unit goes from one block to one `bigalloc` cluster, within the limits of the device. The driver prints that the feature is experimental.
- **c** Hardware for one block, and out-of-place software writes on filesystems with reflink. `max_atomic_write=` sets the largest size.
- **d** Regular files that are immutable and not compressed (`f2fs_iget()`).
- **e** The order is limited so that a folio fits in one request (`max_read`, `max_write`, `max_pages`).
- **f** `ovl_getattr()` hides the atomic write limits of the layer below, because overlayfs does not support the flag.

Run `statx()` with `STATX_WRITE_ATOMIC` on the target: the answer depends on the device as much as on the filesystem. In the lab VM, `labs/lab06/extra/atomic_probe.py` gave these answers (raw output in `results/filesystems/atomic-probe.txt`):

| File on | NVMe disk, hardware unit of 512 bytes | virtio and SCSI disks, no hardware unit |
|---|---|---|
| ext4, with or without `bigalloc` | field present, limits 0: not possible | the same |
| XFS with reflink | 4 KiB to 4 MiB, in software | the same |
| XFS without reflink | limits 0 | the same |
| Btrfs, F2FS | field not reported | the same |

## I.14 Matrix: administration

| Filesystem | Freeze | Grow online | Shrink online | Discard | Export over NFS | Error events | Zoned devices |
|---|---|---|---|---|---|---|---|
| ext4 | ✓ | ✓ | – | ✓ | ✓ | ✓ | – |
| ext2 | ✓ | – | – | – | ✓ | – | – |
| XFS | ✓ | ✓ | experimental | ✓ | ✓ | ✓ | ✓ (realtime) |
| Btrfs | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| F2FS | ✓ | – | ✓ | ✓ | ✓ | ✓ | ✓ |
| NILFS2 | ✓ | ✓ | ✓ | ✓ | ✓ | – | – |
| JFS | ✓ | ✓ (`resize=`) | – | ✓ | ✓ | – | – |
| GFS2 | ✓ | ✓ | – | ✓ | ✓ | – | – |
| OCFS2 | – | ✓ | – | ✓ | ✓ | – | – |
| UBIFS | – | with the volume | – | n/a | – | – | – |
| JFFS2 | – | – | – | n/a | ✓ | – | – |
| FAT | – | – | – | ✓ | option | – | – |
| exFAT | – | – | – | ✓ | – | – | – |
| ntfs, ntfs3 | – | – | – | ✓ | ✓ | – | – |
| EROFS, SquashFS | n/a | n/a | n/a | n/a | ✓ | – | – |
| tmpfs | – | ✓ | ✓ a | n/a | ✓ | – | – |
| overlayfs | – | layer | layer | layer | option | – | – |

"Error events" lists the callers of `fserror_report()`, which sends file error events to fanotify listeners. **a** Not below the space in use.

## I.15 Matrix: limits and dates

| Filesystem | Largest file (driver) | Block or cluster | Links to a file | Last timestamp | Resolution |
|---|---|---|---|---|---|
| ext4, 256-byte inode | 16 TiB (4 KiB blocks) | 1 to 64 KiB | 65000 | 2446 | 1 ns |
| ext4, 128-byte inode; ext2 | ext2: 2 TiB (4 KiB blocks) | 1 to 64 KiB | 32000 for ext2 | **2038** | 1 s |
| XFS with `bigtime` | 8 EiB | 1 to 64 KiB | 2^31 - 1 | 2486 | 1 ns |
| XFS without `bigtime` | 8 EiB | 512 B to 64 KiB | 2^31 - 1 | **2038** | 1 ns |
| Btrfs | 8 EiB | 4 KiB to page size | 65535 | no practical limit | 1 ns |
| F2FS | 3.9 TiB (4 KiB blocks) | page size | 2^32 - 1 | no practical limit | 1 ns |
| JFS | 4 PiB (4 KiB blocks) | 4 KiB | 2^32 - 1 | 2106 | 1 ns |
| UBIFS | 2 TiB | 4 KiB | no limit set | no practical limit | from superblock |
| JFFS2 | 4 GiB | page | – | 2106 | 1 s |
| EROFS | 8 EiB | 512 B to page size | – | no practical limit | 1 ns |
| SquashFS | 8 EiB | 4 KiB to 1 MiB | – | 2106 | 1 s |
| cramfs | 16 MiB | 4 KiB | none | none stored | – |
| FAT | 4 GiB | 512 B to 64 KiB | 1 | 2107 | 2 s |
| exFAT | 8 EiB | 512 B to 32 MiB | 1 | 2107 | 10 ms |
| UDF | 4 TiB | 512 B to page size | 65535 | – | 1 µs |
| NFS v3 | 8 EiB | server | server | 2106 | 1 ns |

Sources: `s_maxbytes`, `s_time_max`, `s_time_gran`, and `s_max_links` in the function that fills the superblock of each driver.

::: embedded
A product sold today can still run in 2038. Check two things: the inode size of ext4 (`dumpe2fs -h`, "Inode size: 256") and the `bigtime` feature of XFS (`xfs_info`). `mke2fs` selects 128-byte inodes for the usage type `small` in some versions and configurations: verify your image, not the manual.
:::

## I.16 Matrix: consistency after a power cut

| Model | Filesystems | After the cut | What you still must do |
|---|---|---|---|
| Metadata journal, ordered data | ext4, OCFS2, GFS2 | Metadata consistent; files show old or new blocks, not garbage | `fsync()` for durability |
| Metadata journal, unwritten extents | XFS, ext4 with `dioread_nolock` | The same guarantee by another method: a new extent reads as zeros until the data is on disk | `fsync()` |
| Metadata journal only | JFS, ext4 with `data=writeback` | Metadata consistent; new files can show old disk contents | `fsync()` |
| Copy-on-write tree | Btrfs | The last committed tree, plus the log tree of `fsync()` | `fsync()`; keep free space |
| Checkpoint and log | F2FS, NILFS2 | The last checkpoint, plus rolled-forward files | `fsync()`; choose `fsync_mode=` |
| Log on raw flash | UBIFS, JFFS2 | The journal is replayed, or the newest valid nodes win | `fsync()`; UBIFS buffers writes |
| In place, no log | FAT, exFAT, ext2, minix, HFS | Lost clusters, directory entries that name missing data | Check at boot, `errors=remount-ro` |
| Immutable | EROFS, SquashFS, cramfs, romfs | Nothing changed | Protect the update procedure |
| Volatile | tmpfs, ramfs | Empty | Copy what matters |
| Remote | NFS, SMB, Ceph | Client writes since the last commit are lost with the client | `fsync()`, `hard` mounts |

No model saves an application that never calls `fsync()`. The safe replacement of a file is the same everywhere: write a temporary file, `fsync()` it, `rename()`, then `fsync()` the directory.

## I.17 Matrix: behavior on flash

| Filesystem | Medium | Overwrite pattern | Wear leveling | Bad blocks | Notes |
|---|---|---|---|---|---|
| UBIFS on UBI | Raw flash | Out of place | UBI, whole flash | UBI | LEB size follows the erase block |
| JFFS2 | Raw flash | Log | Itself, one partition | Itself | Write-through |
| F2FS | Managed flash | Logs of 2 MiB segments | Device | Device | Align sections with the erase unit of the device |
| Btrfs, NILFS2 | Managed flash | Out of place | Device | Device | Metadata writes multiply small updates |
| ext4, XFS | Managed flash | In place, with a journal | Device | Device | The journal writes the same area often: the device must level wear |
| FAT, exFAT | Managed flash | In place; the table is a hot spot | Device | Device | Cards are optimized for the layout of their first format |
| EROFS, SquashFS | Any, through ubiblock on raw flash | None | None needed | UBI | Reads still disturb cells: UBI scrubs |

Managed flash means a device with its own translation layer: eMMC, UFS, SD, USB sticks, SATA and NVMe SSDs.

## I.18 Matrix: memory and code size

"Lines" counts the `.c` and `.h` files of the directory in 7.4 (ext4 and OCFS2 also need `fs/jbd2`, 9613 lines). It is a rough measure of complexity, not of the size of the module.

| Filesystem | Lines | Main memory use beside the page cache |
|---|---|---|
| romfs | 1087 | Almost none |
| cramfs | 1096 | A few cached blocks, one zlib state |
| tmpfs (`mm/shmem.c`) | 6320 | All data and metadata |
| 9p | 6321 | One message buffer for each request |
| SquashFS | 6691 | Decompressors, metadata cache, 3 fragments |
| FAT | 8999 | Cache of cluster chains |
| exFAT | 9016 | Allocation bitmap of the volume |
| EROFS | 9418 | Decompression state for each CPU, managed cache |
| overlayfs | 14513 | Second set of dentries and inodes |
| JFFS2 | 18462 | One reference for each node on flash |
| FUSE | 23093 | Requests, plus the server process |
| ntfs3 / ntfs | 33214 / 42851 | Record and bitmap caches |
| Ceph | 38519 | Capabilities, maps of the cluster |
| UBIFS | 39668 | Index cache, LEB properties, write buffers |
| F2FS | 54066 | NAT and SIT caches, extent caches, bitmaps |
| NFS client | 78185 | Attribute cache, state, requests |
| ext4 | 111443 | Buddy bitmaps, extent status tree, journal |
| Btrfs | 162326 | Extent buffers, extent maps, checksums in flight |
| XFS | 228780 | Buffer cache of metadata, log buffers, extent lists |

## I.19 Matrix: tools and maintenance state

The state is the `S:` line of `MAINTAINERS` in 7.4. "Supported" means that someone is paid to look after the code, "Maintained" that someone does.

| State | Filesystems |
|---|---|
| Supported | AFS, Ceph, SMB client, FUSE, virtiofs, GFS2, ntfs3, OCFS2, OrangeFS, overlayfs, pstore, resctrl, UBIFS, XFS, sysfs, debugfs, configfs, bpf |
| Maintained | 9p, befs, Btrfs, Coda, cramfs, efivarfs, EROFS, exFAT, ext2, ext4, F2FS, HFS, HFS+, HPFS, hugetlbfs, ISO 9660, autofs, NFS client, NILFS2, ntfs, OMFS, procfs, qnx4, SquashFS, tmpfs, UDF, FAT, vboxsf, zonefs, tracefs |
| Odd Fixes | affs, eCryptfs, JFFS2, JFS |
| Orphan | qnx6, spufs |
| No entry of their own | adfs, minix, romfs, ufs, ramfs, devpts, openpromfs: the general VFS entry covers `fs/` |
| Externally maintained | bcachefs (no code in the tree) |

Before you choose a filesystem for a product with ten years of support, read this table with the list of removals in section I.2.

## I.20 Filesystems outside the tree

This course did not test them. The facts below come from `MAINTAINERS` for bcachefs, and from general knowledge of the projects for the others; verify them with the project.

| Filesystem | Where | Points to check |
|---|---|---|
| bcachefs | Own repository, named in `MAINTAINERS`; was in the tree until it was removed before 6.18 | Module for your kernel version, tools of the same version |
| OpenZFS | Separate module, CDDL license | Legal advice for a product that ships it, supported kernel versions, memory |
| FUSE based (ntfs-3g, sshfs, rclone, erofsfuse, squashfuse) | User space | Performance (modules 16 and 17), behavior when the server dies |

An out-of-tree filesystem depends on interfaces that change in each release. `Documentation/filesystems/porting.rst` records the changes that filesystem authors must make.

## I.21 Selection guide

| Need | First choice | Second choice | Avoid |
|---|---|---|---|
| Root filesystem, A/B update | EROFS with dm-verity | SquashFS | A writable root without a reason |
| Root filesystem, smallest image | SquashFS with XZ or Zstandard | EROFS with LZMA | |
| Data on eMMC, UFS, or SD | ext4 | F2FS for many small random writes | FAT |
| Data on raw NAND | UBIFS | | ext4 on `mtdblock` |
| Settings on SPI NOR, a few megabytes | JFFS2 | UBIFS if it is large enough | FAT |
| Video recording, large files | XFS | ext4 | FAT (4 GiB) |
| Card or stick for a PC | exFAT | FAT32 | ext4 |
| Local changes over a read-only root | overlayfs on ext4 or tmpfs | Bind mounts of a few directories | |
| Rollback of the whole system | Btrfs snapshots | A/B with ext4 or EROFS | |
| Detection of silent corruption | Btrfs, or dm-integrity | Checksums in the application | |
| Development root over the network | NFS version 4 | 9p or virtiofs in QEMU | SMB |
| Temporary files | tmpfs with `size=` | | ramfs |
| Privacy of user files | fscrypt on ext4, F2FS, or UBIFS | dm-crypt | eCryptfs |

Module 06 explains the reasons and measures four of these filesystems.
