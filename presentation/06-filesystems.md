---
module: 06
title: Filesystems in detail and compared
part: II
minutes: 60
slides: 44
labs: lab06
kernel: 7.4
---

## Goal: choose a filesystem and defend the choice

After this module you can:

- place any filesystem type in a family, and say what that family guarantees;
- explain what a power cut leaves behind on each model;
- read the capabilities of a driver in its source;
- measure image size, mount time, and read cost, and know what the numbers do not say;
- choose a filesystem for each partition of a product.

Slides 1 to 14 are for the classroom. Slides 15 to 44, titled **Reference**, are for self-study. Appendix I has one sheet for every type in Linux 7.4, and Appendix D every mount option.

::: notes
Linux 7.4 registers about 90 filesystem types, and the kernel mounts a dozen more for its own use. Nobody needs to know them all. What matters is the family, because the family decides the questions that you ask: does it need a device, does it survive a power cut, does it wear the flash, can two machines share it?

Spend the hour on slides 3 to 12. Ask each participant which filesystems their product uses, and why. "It was the default" is the most frequent answer, and this module exists to replace it.
:::

## Four families: what holds the data decides the rest

![D06-1. Filesystem types of Linux 7.4, grouped by what holds the data](../diagrams/graphviz/D06-1-taxonomy.dot)

::: notes
Storage types own a format on a medium. Memory types own pages. Kernel object types own nothing: a read runs a function. The last group forwards the work to another filesystem or to a server.

The VFS sees one difference only: how the superblock is found. `get_tree_bdev()` serves types with `FS_REQUIRES_DEV`, `get_tree_nodev()` those without a device, `get_tree_keyed()` and `get_tree_single()` those that share an instance. Raw flash types use `get_tree_mtd()` (JFFS2) or open a UBI volume (UBIFS), and carry no device flag.

`cat /proc/filesystems` marks with `nodev` every type without `FS_REQUIRES_DEV`.
:::

## A power cut tests the model, not the brand

| Model | Examples | After the cut |
|---|---|---|
| Journal, ordered data | ext4 | Metadata consistent, no foreign data in files |
| Journal, unwritten extents | XFS | The same, by another method |
| Copy-on-write tree | Btrfs | The last committed tree |
| Checkpoint and log | F2FS | The last checkpoint, plus files synced after it |
| Log on raw flash | UBIFS, JFFS2 | Journal replayed, or newest valid nodes |
| In place, no log | FAT, exFAT, ext2 | Lost clusters, broken entries |
| Immutable | EROFS, SquashFS | Nothing changed |

No model makes unsynchronized data durable: only `fsync()` does.

::: notes
Consistent and durable are different promises. A journal keeps the structure valid. It does not promise that the last five seconds of writes exist.

The recipe that works everywhere: write a temporary file, `fsync()`, `rename()`, then `fsync()` the directory. ext4 has a safety net for programs that skip the first `fsync()`: `auto_da_alloc` starts writeback on replace by rename. Do not design on it, because other filesystems differ.

All these models assume that the device obeys cache flushes. Cheap cards that lie about flushes break every one of them. Module 19 presents `dm-log-writes` and `dm-flakey`, which simulate such failures.
:::

## ext4: what fsync() waits for in ordered mode

![D06-2. fsync() on ext4 with data=ordered and delayed allocation](../diagrams/mermaid/D06-2-ext4-ordered.mmd)

::: notes
Follow `ext4_sync_file()`. First `file_write_and_wait_range()` writes the dirty folios: delayed allocation picks blocks now, inside a transaction. Then `ext4_fsync_journal()` asks jbd2 to commit that transaction and waits.

`jbd2_journal_commit_transaction()` runs in the journal thread. It writes ordered data that is still dirty, then the descriptor and metadata blocks, then the commit block with a preflush and FUA, so that the commit block reaches the medium after everything it describes.

Two costs follow. Every `fsync()` waits for at least one device flush, and it also commits the metadata of other processes. Fast commits (`fast_commit` feature) reduce the second cost by logging small deltas in a separate area.
:::

## Four read-write filesystems, four designs

| | ext4 | XFS | Btrfs | F2FS |
|---|---|---|---|---|
| Structure | Block groups | Allocation groups, B+ trees | Copy-on-write trees | Logs and a node table |
| Update | In place + journal | In place + log | Out of place | Out of place |
| Data checksum | No | No | Yes | No |
| Snapshots | No | No | Yes | No |
| Reflink | No | Yes | Yes | No |
| Compression | No | No | Yes | Yes |
| fscrypt / fs-verity | Yes / yes | No / no | No / yes | Yes / yes |
| Resize online | Grow | Grow | Both | Shrink |

::: notes
Derived from the source: `.remap_file_range` for reflink, `s_cop` and `s_vop` for encryption and verity, the resize ioctls for the last line. Appendix I has the full matrices.

ext4 is the reference point: boring, repairable, and enough for most data partitions. XFS wins with large files and many threads. Btrfs is the only one that detects silent corruption of file data, and it pays with more metadata writes. F2FS turns random writes into sequential ones, which helps cheap flash, and pays with garbage collection when the volume is nearly full.

Growing F2FS works offline, with `resize.f2fs`. XFS has an experimental shrink that only removes free space at the end.
:::

## Raw flash needs its own stack: UBI and UBIFS

![D06-8. UBIFS areas, and the UBI mapping from logical to physical erase blocks](../diagrams/svg/D06-8-ubi-ubifs.svg)

::: notes
Raw NAND has no translation layer: no wear leveling, no bad block replacement, pages that you write once and blocks that you erase whole. UBI provides those services, and UBIFS builds a filesystem above logical erase blocks.

UBIFS keeps its index on flash as a wandering tree, so mount does not scan the medium. UBI still has to read two headers in every physical block at attach time, unless fastmap is enabled: attach time grows linearly with the size of the flash. JFFS2 has no index on flash at all, and its mount scans the partition.

Never put ext4 or FAT on `mtdblock`. In the other direction, UBIFS does not work on eMMC or SD: those are block devices with their own translation layer.
:::

## Read-only images: what one small read costs

![D06-9. SquashFS and EROFS layouts, and the cost of a random read](../diagrams/svg/D06-9-squashfs-erofs.svg)

::: notes
Both formats are built once, never fragment, and need no recovery. They answer one question in opposite ways. SquashFS takes a fixed input of 128 KiB and stores whatever comes out. EROFS fills a fixed output of 4 KiB or more, with as much input as fits. A random 4 KiB read therefore needs the whole compressed block in SquashFS, and one aligned cluster in EROFS.

Integrity is a separate layer. Put dm-verity below the image and pass the root hash through a signed command line or initramfs.

EROFS supports a block size up to the page size of the kernel. If the target uses 16 KiB pages, check that the image uses blocks that both your build machine and the target accept.
:::

## overlayfs: one writable view over read-only layers

![D06-3. overlayfs layers, whiteout, and copy-up](../diagrams/svg/D06-3-overlayfs.svg)

::: notes
A lookup merges the layers from top to bottom, and stops at a whiteout (a character device 0/0) or at an opaque directory. Reads go straight to the real file in its layer.

The first open for writing triggers `ovl_copy_up_flags()`. Overlayfs copies into the work directory, calls `fsync()`, then moves the result into the upper layer. A one-byte change to a 200 MB database in the lower layer copies 200 MB, unless the layers share a filesystem with reflink.

Classic surprises: a descriptor opened read-only before copy-up keeps showing the lower file, and `st_ino` can change without `xino`. Factory reset is simple: empty the upper directory, or put it on tmpfs.
:::

## Kernel code: how a driver declares what it can do

```c
/* fs/ext4/super.c */
static struct file_system_type ext4_fs_type = {
	.owner			= THIS_MODULE,
	.name			= "ext4",
	.init_fs_context	= ext4_init_fs_context,
	.parameters		= ext4_param_specs,
	.kill_sb		= ext4_kill_sb,
	.fs_flags		= FS_REQUIRES_DEV | FS_ALLOW_IDMAP | FS_MGTIME |
				  FS_LBS,
};
```

| Capability | Where to look |
|---|---|
| Idmapped mounts, blocks above page size | `fs_flags`: `FS_ALLOW_IDMAP`, `FS_LBS` |
| Reflink, `fallocate()` | `file_operations`: `remap_file_range`, `fallocate` |
| Large folios | calls to `mapping_set_large_folios()` |
| Mount options | the `fs_parameter_spec` table |

::: notes
This is how the matrices of Appendix I were made, and how you can check a claim for your own kernel. A search takes a minute and beats any table found on the web, including ours in two years.

`FS_ALLOW_IDMAP` allows idmapped mounts (module 08). `FS_MGTIME` enables multigrain timestamps: ext4, XFS, Btrfs, F2FS, and tmpfs. `FS_LBS` allows a block size larger than the page: only ext4 and XFS set it in 7.4.

Some capabilities depend on the volume or on the device, so also ask at run time: `statx()` for atomic writes and DAX, `FS_IOC_GETFLAGS` for file attributes, `/sys/fs/ext4/features` for the driver.
:::

## Lab 06: one tree, nine images

Build ext4, F2FS, EROFS, and SquashFS images from the same files, then compare them.

```sh
# Guess first: smallest image? fastest mount? bytes read for one random 4 KiB?
VM_MEM=6G VM_KERNEL=perf VM_TIMEOUT=1500 VM_NAME=lab06 docker/lab/run.sh \
  'python3 labs/lab06/solution/fscompare.py --limit 256 --runs 10 --repeat 3 \
     --count 2000 -o out/lab06.json'
```

1. Complete `start/fscompare.py`: the ext4 image, the mount times, the random reads.
2. Verify it with `labs/lab06/check.sh labs/lab06/start/fscompare.py`.
3. Run the measurement above on the performance kernel.
4. Explain the last column: device bytes for each 4 KiB read.

::: notes
45 minutes with the exercise, 20 minutes if you run the solution and discuss the table. In a one-hour classroom slot, run the solution during the break and use the results on the next slide.

The script writes to `/dev/vda` of the VM. It hashes every file through every mount, so a format that returned wrong data would fail the run.

It times `mount(2)` directly instead of `mount(8)`, which starts a process, probes the device, and updates files in `/run`. It measures read-only mounts, because a read-write mount of ext4 or F2FS also writes to the disk.
:::

## Measured: size and read cost of nine images

| Format | Image, MiB | Image / files | KiB read for 4 KiB | Mount, ms | Read all, MiB/s | Random p50 / p99, µs |
|---------|--|--|---|--|---|---|
| ext4 | 532 | 1.08 | 3.9 | 5.7 | 327 | 100 / 153 |
| F2FS (formatted device) | 865 | 1.76 | 4.0 | 3.0 | 303 | 98 / 229 |
| EROFS, no compression | 492 | 1.00 | 3.9 | 1.1 | 357 | 100 / 160 |
| EROFS LZ4HC, 4 KiB cluster | 281 | 0.57 | 5.9 | 1.1 | 496 | 105 / 228 |
| EROFS LZ4HC, 64 KiB cluster | 247 | 0.50 | 33.2 | 1.2 | 516 | 271 / 885 |
| EROFS LZMA | 219 | 0.44 | 7.1 | 1.5 | 72 | 406 / 656 |
| SquashFS LZ4HC, 128 KiB | 223 | 0.45 | 39.7 | 2.6 | 183 | 331 / 1149 |
| SquashFS Zstandard, 128 KiB | 185 | 0.38 | 33.2 | 1.9 | 228 | 411 / 1397 |
| SquashFS XZ, 128 KiB | 176 | 0.36 | 31.7 | 2.7 | 50 | 1152 / 6426 |

VM data, one reader: 5621 files, 492 MiB. Compare rows that differ by a factor of two or more.

::: notes
Real output of `fscompare.py` in the lab VM, performance kernel. Sizes and device bytes are stable from run to run. Times depend on the disk of the host: between two runs on a quiet host, the ext4 read rate was 490 and then 327 MiB/s, so the first five rows are equal for this test. Raw samples and the system description: `results/filesystems/`.

Read the fourth column. SquashFS with 128 KiB blocks reads 31 to 40 KiB from the device to return 4 KiB. EROFS with 4 KiB clusters reads 6 KiB, and with 64 KiB clusters it behaves like SquashFS: the size of the unit matters more than the name of the format.

The decompressor is the second cost. EROFS LZMA and SquashFS XZ read whole files at 72 and 50 MiB/s, and the p50 of a random read is 0.4 and 1.2 ms. EROFS LZ4HC reads at least as fast as the uncompressed image, because the disk delivers fewer bytes.

The lab kernel builds SquashFS as distributions do: `SQUASHFS_FILE_DIRECT` and one decompressor for each CPU. A run with the Kconfig defaults (one decompressor, one extra copy) gave nearly the same results, because this test has one reader. The option matters when several processes read at the same time, as during boot.

At the same algorithm (LZ4HC), the SquashFS image is 21% smaller than EROFS with 4 KiB clusters, and 10% smaller than with 64 KiB clusters.

F2FS is the size of the device that the script formats, 592 MiB of it in use.
:::

## A decision tree for embedded products

![D06-4. Choosing a filesystem from the medium, the writer, and the need](../diagrams/graphviz/D06-4-selection.dot)

::: notes
Start from the medium, because it excludes the most. Then ask who writes after production. If only the updater writes, use a read-only image with dm-verity, and A/B partitions: no recovery, no wear, and a root filesystem that an attacker cannot change offline.

Put data that changes in its own partition. That way, a corrupted data partition does not stop the boot, and you can format it as a last resort.

ext4 stays the default for data. Leave it when you can name the reason: snapshots, large parallel I/O, or a workload of small random writes that you measured on the real device with `fsync()`.
:::

## Key takeaways

- The family of a filesystem decides its guarantees. Learn the seven consistency models, not ninety names.
- A journal protects the structure. Only `fsync()` protects your data.
- Only Btrfs checks file data on the common read-write filesystems. Elsewhere, use dm-integrity, fs-verity, or your own checksums.
- Raw NAND needs UBI and UBIFS. Managed flash needs a block filesystem.
- Ship the root filesystem read-only: EROFS or SquashFS, with dm-verity below and overlayfs above only where needed.
- The source answers questions about capabilities faster than any table.
- Check the last timestamp: ext4 with 128-byte inodes and XFS without `bigtime` stop in 2038.

::: notes
If participants remember one sentence, choose the second one. Most field problems that people blame on a filesystem are missing `fsync()` calls, a full volume, or a card that ignores flushes.

The 2038 point is concrete: `dumpe2fs -h image | grep 'Inode size'` takes a second, and a product sold today may still run then. The values come from `ext4_fill_super()` helpers (`EXT4_NON_EXTRA_TIMESTAMP_MAX`) and from `xfs_fs_fill_super()` (`XFS_LEGACY_TIME_MAX`).

The reference slides follow the quiz. Modules 17 and 18 build tinyfs, a small filesystem with a superblock, bitmaps, inodes, and directories.
:::

## Quiz

1. After a power cut, an ext4 file has its new name but a length of zero. The application wrote a temporary file, then renamed it. What is missing?
2. Why does F2FS need fewer rewrites of metadata than a plain log-structured filesystem when a data block moves?
3. Your SquashFS root filesystem boots slowly, with many small reads. Name two changes to try.
4. A colleague formats a raw NAND partition with ext4 through `/dev/mtdblock4`. What goes wrong?
5. Which common filesystem reports an error when a bit flips in the data of a file, and what does it need to repair it?

::: notes
1. An `fsync()` on the temporary file before the rename, and one on the directory after it. `auto_da_alloc` often hides the bug on ext4, but not with every pattern or option.
2. The node address table. An inode names a node by its ID. When a node moves, only its NAT entry changes, and the update stops there instead of climbing to the root.
3. Rebuild with smaller blocks (`mksquashfs -b 32K`), or switch to EROFS. A faster decompressor (LZ4 or Zstandard rather than XZ) also helps. Measure on the target.
4. `mtdblock` has no wear leveling and no bad block management, and it rewrites a whole erase block for each small write. The device wears out, and a power cut during an erase loses neighboring data. Use UBI and UBIFS.
5. Btrfs, with its data checksums. To repair, it needs a second copy: a DUP or RAID1 profile. With a single copy, the read fails with EIO, which is still better than wrong data.
:::

## Reference: ext2, ext3, and ext4 share one driver

| Feature | ext2 | ext3 | ext4 |
|---|---|---|---|
| Journal | No | jbd2 | jbd2, fast commits |
| Block map | Indirect blocks | Indirect blocks | Extents |
| Allocation | At `write()` | At `write()` | Delayed, multiblock |
| Largest file, 4 KiB blocks | 2 TiB | 2 TiB | 16 TiB |
| Metadata checksum | No | No | CRC32C |
| Timestamps end | 2038 | 2038 or 2446 | 2446 with 256-byte inodes |

The ext4 driver mounts all three. The separate ext2 driver is marked deprecated.

::: older
The ext3 driver left the tree long ago. A volume created by ext3 still mounts, as type `ext3` or `ext4`.
:::

::: notes
`CONFIG_EXT4_USE_FOR_EXT2` makes `fs/ext4` register `ext2` and `ext3`. Features live in three sets of bits in the superblock: compatible, incompatible, and read-only compatible. A kernel that does not know an incompatible bit refuses the mount; with an unknown read-only compatible bit, it accepts only a read-only mount.

That matters for bootloaders. A recent `mke2fs` may enable `metadata_csum_seed` or `orphan_file`, and an older U-Boot or kernel then refuses the volume. Freeze the feature list in your build: `mke2fs -O` with explicit names, or your own `mke2fs.conf`.

`tune2fs -O` adds some features later, but the size of the inodes cannot change on a volume in service.
:::

## Reference: ext4 on disk

![D06-5. ext4 block groups, one group in detail, and the extent tree of an inode](../diagrams/svg/D06-5-ext4-layout.svg)

::: notes
`Documentation/filesystems/ext4/` describes the format field by field. The group descriptor gives the location of the bitmaps and of the inode table. Copies of the superblock and descriptors exist in a few groups (`sparse_super`), and `e2fsck -b` uses them when the first one is damaged.

The 60 bytes of `i_block` hold either 15 block pointers, or an extent header with four entries, or the first bytes of a small file with `inline_data`. One extent describes at most 32768 written blocks, or 32767 unwritten ones.

The number of inodes is fixed at format time (`mke2fs -i` or `-N`). A volume can be full of tiny files with free blocks left: `df -i` shows it.

Inspect with `dumpe2fs`, `debugfs -R 'stat <12>'`, and `filefrag -v`.
:::

## Reference: ext4 journal modes and tuning

| Mode | Data | Cost | Use |
|---|---|---|---|
| `data=ordered` (default) | Written before the commit | One extra wait | Almost always |
| `data=writeback` | No order | Lowest | Data you can recreate |
| `data=journal` | Through the journal | Written twice | Deprecated, removal announced for January 2028 |

- `commit=` bounds the age of a transaction: 5 seconds by default. A larger value saves flash writes and loses more.
- `fast_commit` (a feature, not an option) makes `fsync()` cheaper.
- `buffered_iomap` in 7.4 is in development and off by default.

::: embedded
Set `errors=remount-ro`, and let a watchdog or a service react to the read-only state.
:::

::: notes
The default error behavior is stored in the superblock (`tune2fs -e`), and `mke2fs` writes `continue`. A product should not continue on corruption.

`ext4_check_journal_data_mode()` prints the deprecation of `data=journal`. That mode also disables delayed allocation, direct I/O, large folios, and fast commits.

`dioread_nolock` is on by default in the code (`ext4_set_def_opts()`), although `Documentation/admin-guide/ext4.rst` still says the opposite. With it, buffered writes go to unwritten extents, which become written after the I/O completes. A crash then shows zeros, never old data.

Atomic writes with `RWF_ATOMIC` work with direct I/O, on hardware that supports them. The unit is one block, or up to one cluster with `bigalloc`.
:::

## Reference: XFS structure

- **Allocation groups** of up to 1 TiB, each with its own free space, inode, reverse mapping, and reference count B+ trees. Threads in different groups do not share locks.
- **Extents** in the inode, then in a B+ tree. No fixed number of inodes.
- **Log**: deferred operations and intents. A long operation becomes a chain of small transactions that recovery can finish.
- **Realtime device**: a second area for file data only, which can be a zoned device in 7.4.
- **Delayed allocation** with speculative preallocation past the end of file.

::: warning
`du` can report more than the file size while a file grows: that is the speculative preallocation. It goes away after close, or set `allocsize=`.
:::

::: notes
Every metadata block of the V5 format carries a CRC32C, its own location, the UUID, and the owner. A block written to the wrong place is therefore detected, not only a damaged one.

The free space of a group has two indexes: by position and by size. Reflink uses the reference count tree, and turns overwrites of shared blocks into copy-on-write (`xfs_reflink.c`). The reverse mapping tree lets online repair rebuild the other trees.

Data is not journaled. New extents stay unwritten until the data I/O completes, so a crash shows zeros rather than old data. A file can still end shorter than the application expects: call `fsync()`.
:::

## Reference: XFS in 7.4

| Capability | State in 7.4 |
|---|---|
| Block size | Up to 64 KiB, also above the page size |
| Atomic writes | Hardware, and software through copy-on-write with reflink |
| Online check and repair | `xfs_scrub`, `fs/xfs/scrub/` |
| Zoned storage | Realtime device made of zones |
| Shrink | Experimental, free space at the end only |
| V4 format | Off by default, removal announced for September 2030 |

```sh
mkfs.xfs -m reflink=1,bigtime=1 /dev/vdb
xfs_info /mnt                 # geometry and features
xfs_growfs /mnt               # grow to the size of the device
xfs_io -c 'statx -r' /mnt/f   # atomic write limits in the raw output
```

::: notes
`xfs_get_atomic_write_min()`, `_max()`, and `_max_opt()` compute the limits that `statx()` returns. When the hardware limit is too small, XFS writes the new data elsewhere and exchanges the mapping in one transaction. It is slower, but works on any device. `max_atomic_write=` sets the limit at mount, because the log reservation depends on it.

Check the V5 format with `xfs_info`: `crc=1`. There is no conversion in place from V4: copy the data to a new volume.

The commands were not run for this slide. The versions of xfsprogs and the kernel should match: old tools refuse volumes with new features.
:::

## Reference: Btrfs is a forest of copy-on-write trees

![D06-6. Btrfs trees, and a snapshot that shares unchanged blocks after one write](../diagrams/graphviz/D06-6-btrfs.dot)

::: notes
All trees use the same node format: a header with a checksum and a generation, then keys. A change copies the leaf and every node up to the root of that tree, and the new roots go into the root tree. The transaction becomes visible when the superblock is written.

A snapshot copies only the root node of a subvolume and adds references. Its cost does not depend on the size of the subvolume. The cost comes later: each first write to a shared path copies it.

`fsync()` does not commit everything. It writes a small log tree for the file (`tree-log.c`), which a mount after a crash replays.

The chunk tree adds a second level of mapping, from logical addresses to devices. That is how one filesystem spans several devices and mixes profiles.
:::

## Reference: Btrfs in practice

| Need | Command or option |
|---|---|
| Snapshot before an update | `btrfs subvolume snapshot -r / /.snap/v1` |
| Incremental copy to another device | `btrfs send -p old new`, piped into `btrfs receive` |
| Verify all data | `btrfs scrub start -B /` |
| Compress | `compress=zstd:3` |
| Real space use | `btrfs filesystem usage /` |
| Database files | `chattr +C` on the empty directory |

::: warning
Keep free space. When every chunk is allocated, deleting a file needs new metadata blocks too, and can fail with ENOSPC.
:::

::: notes
`df` cannot be exact: the answer depends on the profile of future chunks. Use `btrfs filesystem usage`, and watch "Device unallocated". A balance with a filter (`-dusage=20`) frees half-empty chunks.

`chattr +C` (or `nodatacow`) overwrites in place, without checksum or compression. It avoids fragmentation for databases and virtual disks, and gives up what makes Btrfs special.

Metadata has two copies by default on one device (DUP profile), which protects against single bad blocks. Data has one: scrub detects corruption but cannot repair it without a second copy.

Blocks larger than the page size need `CONFIG_BTRFS_EXPERIMENTAL` in 7.4. The Btrfs manual still advises against RAID5 and RAID6 for production.
:::

## Reference: F2FS on disk

![D06-7. F2FS areas, the six logs of the main area, and the node address table](../diagrams/svg/D06-7-f2fs-layout.svg)

::: notes
A plain log-structured filesystem has the "wandering tree" problem: moving a data block changes its parent, which moves, and so on up to the root. F2FS cuts the chain with the node address table. Parents refer to nodes by ID, and only the NAT knows the address.

The checkpoint area has two packs, written in turn. The NAT and SIT also have two copies, and the checkpoint tells which one is current. A mount takes the newest valid pack, then replays the files that `fsync()` wrote since then: direct nodes carry a mark for that purpose.

Six logs separate data by expected life. Blocks that die together sit in the same segment, so garbage collection copies less.
:::

## Reference: F2FS in practice

- Leave 10 to 20% of the space free: garbage collection in the foreground is what users feel as a freeze.
- `fsync_mode=strict` for databases that expect the order of ext4 and XFS.
- `errors=remount-ro`: the default is `continue`.
- Compression reduces writes. It returns space only after `F2FS_IOC_RELEASE_COMPRESS_BLOCKS`.
- `checkpoint=disable` turns the mount into a trial: an update can roll back to the previous state.

::: warning
The block size of F2FS equals the page size of the kernel. A volume made for 4 KiB pages does not mount on a kernel with 16 KiB pages.
:::

::: notes
The check is in `sanity_check_raw_super()`: `log_blocksize` must equal `PAGE_SHIFT`. A product line that moves to 16 KiB pages needs a migration plan for its data partitions.

Watch `/sys/fs/f2fs/<device>/` (free segments, dirty segments, `gc_*`) and `/sys/kernel/debug/f2fs/status` for the balance between foreground and background garbage collection.

`f2fs_iget()` enables large folios only for immutable files without compression, so do not expect the gains that ext4 and XFS get from them.

The kernel shrinks a mounted volume (`f2fs_resize_fs()` rejects a larger size). `resize.f2fs` grows it offline.
:::

## Reference: UBI and UBIFS in practice

```sh
ubiformat /dev/mtd3                        # keeps the erase counters
ubiattach -m 3                             # creates /dev/ubi0
ubimkvol /dev/ubi0 -N rootfs -s 64MiB
ubimkvol /dev/ubi0 -N data -m              # the rest of the flash
mount -t ubifs ubi0:data /data
```

- Never use `flash_erase` on a UBI partition: it destroys the erase counters.
- `chk_data_crc` checks file data on each read. It is off by default.
- One UBI device over the whole flash levels wear better than one for each partition.
- `ubiblock` presents a UBI volume as a read-only block device, for SquashFS or EROFS.

::: notes
The commands were not run for this slide. The lab kernel has `nandsim` and `ubi` as modules, so you can try them in the VM.

UBI reserves blocks for bad block replacement: by default 20 for each 1024 (`CONFIG_MTD_UBI_BEB_LIMIT`). Its atomic LEB change (`ubi_leb_change()`) is what makes the UBIFS superblock update safe.

UBIFS has write-back caching, so `fsync()` matters as it does on ext4. Its `df` is a careful estimate, because compression and index growth are unknown in advance.

For signed systems, `auth_key=` authenticates the index and the journal with a keyed hash. fscrypt alone hides contents but does not detect changes.
:::

## Reference: JFFS2, for small partitions only

| | JFFS2 | UBIFS |
|---|---|---|
| Layer below | MTD | UBI on MTD |
| Index | Rebuilt in RAM at mount | On flash |
| Mount time | Grows with the content | Nearly constant, UBI attach is linear |
| Write cache | None | Write-back |
| Smallest sensible size | A few erase blocks | Some megabytes |
| Compression | LZO, zlib | LZO, zlib, Zstandard |
| Maintenance | Odd Fixes | Supported |

::: notes
JFFS2 keeps a small structure in memory for every node on the medium, and scans the nodes at mount. `CONFIG_JFFS2_SUMMARY` stores a summary at the end of each erase block to make the scan shorter; it is off by default, and `sumtool` adds summaries to an image.

It remains a reasonable choice for a configuration partition of a few megabytes on SPI NOR, where UBI would use too large a share for its own headers and reserve. UBI needs whole erase blocks for its volume table and for wear leveling.

"Odd Fixes" in `MAINTAINERS` means that patches are accepted, but nobody works on it regularly. Plan new products accordingly.
:::

## Reference: build options that decide the result

| | SquashFS | EROFS |
|---|---|---|
| Compression unit | `-b 128K` (4 KiB to 1 MiB) | `-C 65536` (physical cluster) |
| Algorithm | `-comp zstd`, `xz`, `lz4`, `lzo`, `gzip` | `-zlz4hc`, `-zlzma`, `-zdeflate`, `-zzstd` |
| Small files | Fragments; `-no-fragments` | `-Eztailpacking`, `-Efragments` |
| Duplicates | Whole files | `-Ededupe`, parts of files |
| Reproducible | `-all-time 0 -mkfs-time 0` | `-T 0 -U <uuid>` |
| Ownership | `-all-root` | `--all-root` |

::: embedded
Uncompressed EROFS suits a fast eMMC with a slow CPU: no decompression, and direct reads in the page cache.
:::

::: notes
Two kernel options change SquashFS at run time. `CONFIG_SQUASHFS_FILE_DIRECT` decompresses straight into the page cache instead of through a buffer. The decompressor choice (single, multi, percpu, or `threads=`) decides how many CPUs work at a time. A single decompressor serializes the boot of a system with many services.

EROFS decompresses in place when it can, and `cache_strategy=readaround` keeps the clusters at the ends of a request, which helps mixed reads.

Reproducible images need fixed timestamps, a fixed UUID, and a sorted input. Compare two builds with `cmp`, then with `diffoscope` if they differ.

Option names are those of the current tools; run `mkfs.erofs --help` for the version in your build system.
:::

## Reference: cramfs and romfs, the smallest drivers

| | cramfs | romfs |
|---|---|---|
| Lines of code | 1096 | 1087 |
| Compression | zlib, 4 KiB pages | None |
| Largest volume | 256 MiB | below 4 GiB |
| Largest file | 16 MiB | below 4 GiB |
| Timestamps, owners | No, truncated | No |
| Direct mapping from flash | Yes, from memory-mapped MTD | Yes, without an MMU |
| Maintenance | Maintained | No own entry |

Use them when code size or execute-in-place decides. Otherwise EROFS and SquashFS are better in every column.

::: notes
Execute-in-place means that the CPU fetches instructions directly from NOR flash. The program text uses no RAM. `cramfs_physmem_mmap()` maps the pages of an uncompressed file when they are aligned and contiguous; data and compressed files still use the page cache.

`cramfs` was once announced as obsolete in favor of SquashFS, then came back for systems with a few megabytes of RAM.

EROFS can do something similar on persistent memory with `dax=always`, for uncompressed files.

These are good drivers to read: `fs/romfs/super.c` and `fs/cramfs/inode.c` are complete filesystems in about a thousand lines.
:::

## Reference: FAT and exFAT, formats for exchange

| | FAT32 | exFAT |
|---|---|---|
| Largest file | 4 GiB - 1 | Limited by the volume |
| Free space | In the allocation table | Bitmap |
| Contiguous files | Follow the chain | Skip the table |
| Names | 255 UTF-16 units; short name too | 255 UTF-16 units |
| Checksum | None | Directory entry sets, boot region |
| Owner, mode, links | None | None |
| Journal | None | None |

::: warning
A power cut can lose directory entries on both. Keep the state of the device elsewhere, and mount the boot partition read-only.
:::

::: notes
Both drivers set a dirty flag at mount and clear it at unmount. `errors=remount-ro` is the default for both.

Update a file on the EFI or boot partition with care: write the new file under a temporary name, `fsync()` it, rename, then sync the directory. The rename is not atomic on the medium, because the driver changes two directory entries in place. A robust updater keeps two copies and lets the bootloader check them.

Since every file belongs to the mounter, `uid=`, `fmask=`, and `dmask=` are the only access control. Add `nosuid,nodev,noexec` for removable media.

`utf8` for vfat is better than `iocharset=utf8`, which makes names case-sensitive.
:::

## Reference: NTFS has two drivers in 7.4

| | `ntfs` | `ntfs3` |
|---|---|---|
| In the tree | Since 7.1, new code | Since 5.15 |
| I/O path | iomap | iomap and buffer heads |
| Windows log | Checked, then emptied | Replayed at mount |
| Default on error | Continue | Refuses a dirty volume without `force` |
| Alternate streams | `streams_interface=windows` | `ads`, on by default |
| Maintenance | Maintained | Supported |

::: older
The first `ntfs` driver, with very limited writes, left the tree between 6.6 and 6.12. The name came back in 7.1 with different code and different options.
:::

::: notes
The mount type selects the driver. A script with `mount -t ntfs` ran the old driver in 6.6, failed in 6.18, and runs the new driver in 7.4: check `/proc/filesystems` and the options that you pass.

`log_replay()` in `fs/ntfs3/fslog.c` implements the log of Windows. `load_and_check_logfile()` in `fs/ntfs/super.c` checks that the log is clean, and `ntfs_empty_logfile()` empties it before writes. Neither driver writes a journal for its own changes in the way that ext4 does.

Set `fmask=` and `dmask=` for `ntfs`: the documentation gives strict defaults, but the code starts from zero.

Windows "fast startup" leaves a volume hibernated, and writing to it corrupts what Windows resumes. `ntfs` looks for that state (`check_windows_hibernation_status()`). In `ntfs3` we found no such check: disable fast startup, or mount read-only.
:::

## Reference: UDF, ISO 9660, and HFS+

| Type | Use | Write | Watch out |
|---|---|---|---|
| `iso9660` | Boot media, installers | No | Rock Ridge or Joliet needed for long names |
| `udf` | DVD, Blu-ray, some USB disks | Depends on the medium and version | 4 TiB file limit in the driver |
| `hfsplus` | Disks of older Macs | Only without a journal | Read-only if journaled, unless `force` |
| `hfs` | Floppies and disks before 1998 | Yes | Names of 31 characters |

APFS, the format of current Macs, has no driver in the tree.

::: notes
A hybrid ISO image also contains a partition table, so the same file boots from a CD and from a USB stick. The kernel mounts the ISO 9660 part.

zisofs stores compressed files in an ISO image, and the kernel decompresses them (`CONFIG_ZISOFS`). SquashFS inside an ISO is more common in live systems: the ISO holds one large image, mounted through a loop device.

`hfsplus_fill_super()` prints a warning and mounts read-only when the volume has a journal. The driver cannot replay that journal, so writing would make it inconsistent.

UDF covers versions up to 2.60 for reading, with restrictions for writing.
:::

## Reference: NILFS2, JFS, zonefs, and minix

| Type | Idea | When it helps |
|---|---|---|
| `nilfs2` | A log that keeps a checkpoint every few seconds | Undo mistakes without planning snapshots |
| `jfs` | Extents and a small metadata journal | Existing volumes |
| `zonefs` | One file for each zone of the device | An application that manages zones itself |
| `minix` | Bitmaps, inodes, and indirect blocks | Teaching |

::: notes
NILFS2 never overwrites. Every checkpoint is a consistent state, and `chcp` turns one into a snapshot that you mount read-only with `cp=N`. A user space daemon cleans old segments. It has no extended attributes, so it cannot hold SELinux labels or file capabilities.

zonefs exposes sequential zones as files that accept only direct appends at the write pointer, and conventional zones as ordinary files. Truncating a sequential file to zero resets the zone. It is a thin layer for databases on zoned drives.

tinyfs, the filesystem of modules 17 and 18, is close to minix in its structure. Read `fs/minix/` after module 18: about the same concepts, with thirty years of compatibility.
:::

## Reference: drivers that left the tree, and why it matters

| Release | Gone | Arrived |
|---|---|---|
| 6.7 to 6.12 | old `ntfs` | bcachefs |
| 6.13 to 6.18 | reiserfs, sysv, bcachefs | |
| 6.19 to 7.1 | | `nullfs`, new `ntfs` |
| 7.3 | efs, freevxfs | `failfs` (internal) |
| 7.4 | bfs | |

A product with ten years of support outlives drivers. Before you choose one, read its `S:` line in `MAINTAINERS`, and count its recent commits.

::: warning
"Odd Fixes" in 7.4: JFFS2, JFS, eCryptfs, affs. "Orphan": qnx6, spufs.
:::

::: notes
The table compares the listings of `fs/` in each release. Removals follow a pattern: no maintainer, no users who report, and an old interface that blocks a conversion, for example from buffer heads or from the old mount interface.

`Documentation/process/` and the removal messages in the drivers give notice. XFS prints a warning for V4 volumes, ext4 for `data=journal`, Kconfig for ext2.

To read data from a removed type, boot an older kernel in a virtual machine with the disk attached read-only. Keep such an image with the archives of a long-lived product.
:::

## Reference: tmpfs, ramfs, and hugetlbfs

| | tmpfs | ramfs | hugetlbfs |
|---|---|---|---|
| Limit | `size=`, half of the RAM | None | Pool of huge pages |
| Swap | Yes, unless `noswap` | No | No |
| Attributes, ACL, quota | Yes | No | No |
| `write()` | Yes | Yes | No, `mmap()` only |
| Use | `/tmp`, `/run`, shared memory | Early boot | Databases, virtual machines |

::: embedded
Without swap, a page of tmpfs stays in RAM until you delete the file. A log on tmpfs without rotation ends in the out-of-memory killer.
:::

::: notes
In tmpfs the page cache is the storage: `shmem_get_folio_gfp()` finds a folio or allocates it, and `shmem_writeout()` moves it to swap. `/dev/shm`, `memfd_create()`, and anonymous shared mappings use the same code, even without a mount.

The root filesystem of the initramfs is a tmpfs or a ramfs, chosen in `init_rootfs()`. Free its contents with `switch_root` when you leave it.

`huge=within_size` or `advise` reduces page faults for large files, at the cost of internal fragmentation. The default is `never`.

`casefold` on tmpfs gives case-insensitive directories, a request from compatibility layers for games.
:::

## Reference: pseudo filesystems are interfaces

| Mount | Type | Contract |
|---|---|---|
| `/proc` | procfs | ABI. Text formats do not change |
| `/sys` | sysfs | ABI. One value for each file |
| `/sys/fs/cgroup` | cgroup2 | ABI |
| `/sys/kernel/config` | configfs | `mkdir` creates a kernel object |
| `/sys/kernel/tracing` | tracefs | Mostly stable |
| `/sys/kernel/debug` | debugfs | No contract at all |
| `/sys/fs/pstore` | pstore | Crash logs of the previous boot |

::: security
Do not mount debugfs on a product, or build with `CONFIG_DEBUG_FS_ALLOW_NONE`. Mount `/proc` with `hidepid=` where users share a device.
:::

::: notes
`proc_fs_parameters` in 7.4 accepts `gid=`, `hidepid=`, `subset=`, and `pidns=`. The last one selects the PID namespace by path or descriptor. `subset=pid` hides everything except processes, which suits containers.

procfs and sysfs carry `FS_USERNS_MOUNT_RESTRICTED`: a user namespace may mount them only if the same instance is already fully visible, so that a container cannot uncover files that its manager hid.

configfs is the opposite of sysfs: the kernel exports its objects in sysfs, and user space creates objects in configfs. The USB gadget stack is the example that embedded engineers meet.
:::

## Reference: durability of overlayfs, and eCryptfs

| `fsync=` | Data copy-up | Directory and metadata copy-up | Use |
|---|---|---|---|
| `auto` (default) | `fsync()` | Not synchronized | Most systems |
| `strict` | `fsync()` | `fsync()` | Upper on a filesystem without a common journal |
| `volatile` | None | None | Containers that you can lose |

- `metacopy=on` copies only metadata for `chmod` and `chown`.
- `verity=require` refuses a lower file whose digest does not match.
- **eCryptfs** encrypts file by file, "Odd Fixes". Prefer fscrypt.

::: notes
The modes come from `Documentation/filesystems/overlayfs.rst`, "Durability and copy up". On ext4 or XFS, the journal commits the parent directory together with the file, so `auto` is enough. On UBIFS, test `strict`.

After a `volatile` mount, overlayfs leaves `workdir/work/incompat/volatile`. The next mount refuses that work directory: the content may be incomplete. Delete both directories.

`metacopy` with an untrusted upper layer is dangerous: a forged redirect attribute could expose any lower file. Leave it off for removable upper layers.

The lower layers must not change while mounted. The behavior is then undefined, but the kernel does not crash.
:::

## Reference: NFS and SMB clients

| | NFS | SMB |
|---|---|---|
| Server dies | `hard`: wait forever | `soft`: error after a delay |
| Cache rule | Close-to-open | Leases (`cache=strict`) |
| Attribute life | 3 to 60 s | 1 s |
| Permissions | User IDs or Kerberos | User of the mount, or `multiuser` |
| Encryption | `xprtsec=tls`, `krb5p` | `seal` |
| Parallel links | `nconnect=` | `multichannel` |
| Large folios | Yes | Yes |

::: warning
Neither client sends file change events for changes made by another machine: inotify sees only local activity.
:::

::: notes
The defaults differ on the point that matters most. An NFS mount is `hard`: processes wait in uninterruptible sleep (only a fatal signal ends it), and no data is lost. An SMB mount is `soft`: `ctx->retry` starts at 0 in `smb3_init_fs_context()`, and applications must handle errors.

Close-to-open means that a client sees changes made by others when it opens the file after they closed it. Two machines that keep a file open need locks.

UDP support for NFS is disabled by default (`CONFIG_NFS_DISABLE_UDP_SUPPORT`). Old bootloaders that use NFS over UDP or version 2 need a matching server, not this client.

Modules 09 to 12 cover servers, options, and automatic mounts.
:::

## Reference: Ceph, AFS, 9p, and virtiofs

| Type | Server | Cache | Typical use |
|---|---|---|---|
| `ceph` | Cluster of storage and metadata nodes | Capabilities | Data centers, snapshots of directories |
| `afs` | Cells with volumes | Callbacks | Universities |
| `9p` | QEMU, or any 9P server | None by default | Shared folder in a virtual machine |
| `virtiofs` | `virtiofsd` on the host | FUSE rules, DAX | The same, faster |

The labs of this course reach `/work` through 9p.

::: notes
9p, AFS, Ceph, and SMB share the netfs library (`fs/netfs/`) for the page cache and for local caching. NFS uses its own code, plus FS-Cache. The library matters for bugs and for features: 9p and Ceph still do not enable large folios in 7.4.

With `cache=none`, each 9p operation is a round trip. `cache=loose` is fast and wrong as soon as the host changes a file. Raise `msize=` for large sequential reads.

virtiofs speaks the FUSE protocol over virtio queues. With a DAX window, the guest maps pages of the host page cache: no copy, and one copy in memory for all guests. DAX needs support in the device, in QEMU, and in `virtiofsd`.
:::

## Reference: cluster filesystems share a disk

- **GFS2** and **OCFS2** let several nodes mount the same block device read-write.
- Each node has its own journal. A distributed lock manager (DLM) orders access. When a node dies, another one replays its journal, after fencing.
- `lock_nolock` mounts GFS2 on one node, without a cluster.
- OCFS2 also has reflink.

::: warning
Two machines that mount the same ext4, XFS, or Btrfs volume read-write destroy it. This includes the host and its virtual machine, and both ports of a shared USB disk.
:::

::: notes
A shared disk only gives shared blocks. Each kernel keeps its own page cache, bitmaps, and journal, and does not know that another one allocated the same block.

Fencing means that the cluster makes sure that a silent node cannot write any more, for example by cutting its power. Without it, replaying the journal of a node that is only slow corrupts the volume.

ext4 has a guard for mistakes: the multiple mount protection feature (`mmp`), which writes a sequence block and refuses a second mount. It is a seat belt, not a cluster.

For most embedded systems, one server and NFS or SMB is simpler, and right.
:::

## Reference: outside the tree

| Option | License and location | Question to ask |
|---|---|---|
| OpenZFS | CDDL, separate module | Can the product ship it, and who tracks kernel changes? |
| bcachefs | GPL, own repository | Which kernel versions does its module support? |
| FUSE servers | User space | Are the costs that modules 16 and 17 describe acceptable? |

bcachefs was in the tree in 6.12 and is gone in 6.18. `MAINTAINERS` in 7.4 calls it "Externally maintained".

::: note
This course did not build or test these filesystems.
:::

::: notes
The cost of an external module is the interface, not the installation. Between 6.12 and 7.4, the VFS changed the signatures and the locking rules that filesystems use; `Documentation/filesystems/porting.rst` records them. Each change reaches your product with the kernel update, on the day when you need a security fix.

FUSE inverts the trade: the protocol is a stable ABI, so a server from ten years ago still works. The price is performance and the behavior when the process dies.

Licenses are a matter for lawyers. State the facts to them: the module is not derived from the tree, it is under the CDDL, and the product would distribute both.
:::

## Reference: integrity and encryption, by layer

| Tool | Layer | Protects | Write | With |
|-----|---|-------|--|-----|
| dm-verity | Block | Image, against change | No | Any image |
| fs-verity | File | File, against change | No | ext4, F2FS, Btrfs |
| dm-integrity | Block | Against corruption | Yes | Any on block |
| dm-crypt | Block | Contents and structure | Yes | Any on block |
| fscrypt | File | Contents and names | Yes | ext4, F2FS, UBIFS, Ceph |
| `auth_key=` | UBIFS | Against offline change | Yes | UBIFS |

::: security
Encryption hides, and does not authenticate. Use dm-crypt with an integrity tag, or dm-verity, against an attacker who can write to the storage.
:::

::: notes
A verified boot chain ends in dm-verity: the bootloader checks the kernel, the kernel command line or a signed initramfs carries the root hash, and each block is checked when it is read. A changed block gives EIO, or a restart with the option of dm-verity.

fs-verity seals one file with a Merkle tree stored past its end. Package managers and overlayfs (`verity=require`) use the digest.

fscrypt uses one policy for each directory tree and one key for each user, and leaves sizes, dates, and the shape of the tree visible. ext4 disables large folios on a filesystem with the `encrypt` feature in 7.4, which costs throughput even for files that are not encrypted.
:::

## Reference: feature matrix

| | xattr / ACL | Casefold | Project quota | Idmapped mounts | Freeze | Zoned |
|---|---|---|---|---|---|---|
| ext4 | Yes / yes | Yes | Yes | Yes | Yes | No |
| XFS | Yes / yes | ASCII, deprecated | Yes | Yes | Yes | Realtime |
| Btrfs | Yes / yes | No | qgroups | Yes | Yes | Yes |
| F2FS | Yes / yes | Yes | Yes | Yes | Yes | Yes |
| UBIFS | Yes / no | No | No | No | No | No |
| EROFS | Yes / yes | No | – | Yes | – | No |
| SquashFS | Yes / no | No | – | Yes | – | No |
| tmpfs | Yes / yes | Yes | No | Yes | No | – |

::: notes
Appendix I has the rest: 20 filesystems and seven matrices.

Two cells surprise people. UBIFS has extended attributes but no access control lists (`fs/ubifs/xattr.c` says so), which matters for systemd and for some package formats. SquashFS has no access control lists either: `tar` and `mksquashfs` keep only what the format can store.

Freeze is the `FIFREEZE` ioctl, which `fsfreeze` and snapshot tools use: `freeze_fs` in the superblock operations.

Idmapped mounts need `FS_ALLOW_IDMAP`. UBIFS, NFS, and SMB do not set it in 7.4, so containers with a user namespace need another solution on them.
:::

## Reference: the modern I/O path, by filesystem

| | Large folios | Block > page | `RWF_ATOMIC` | Uncached | DAX |
|---|---|---|---|---|---|
| ext4 | Yes, except `encrypt` | Yes | Hardware | Yes | Yes |
| XFS | Yes | Yes | Hardware, software | Yes | Yes |
| Btrfs | Yes | Experimental | No | No | No |
| F2FS | Immutable files | No | Own ioctl | No | No |
| EROFS | Yes | No | – | No | Yes |
| tmpfs, NFS, SMB | Yes | No | No | NFS | No |
| FUSE | Yes, one request | No | No | No | virtiofs |
| FAT, exFAT, NTFS, Ceph, 9p | No | No | No | No | No |

::: notes
This answers verification item V09, from the source of 7.4. Large folios: `mapping_set_large_folios()` and its variants. Blocks above the page size: `FS_LBS`. Atomic writes: `FMODE_CAN_ATOMIC_WRITE`, set in `ext4_file_open()` and `xfs_file_open()`. Uncached buffered I/O: `FOP_DONTCACHE`.

The conditions matter. ext4 disables large folios for the whole filesystem when the `encrypt` feature is present, and for files with `data=journal`. F2FS uses them for immutable files without compression. FUSE limits a folio to what fits in one request.

overlayfs passes reads and writes to the layer below, but hides atomic write limits, because it does not support the flag.

Module 13 explains each mechanism.
:::

## Reference: limits and last dates

| Filesystem | Largest file | Last timestamp | Set by |
|---|---|---|---|
| ext4, 256-byte inodes | 16 TiB with 4 KiB blocks | 2446 | `ext4_max_size()` |
| ext4, 128-byte inodes | 16 TiB with 4 KiB blocks | **2038** | inode size at `mke2fs` |
| XFS | 8 EiB | 2486, or **2038** without `bigtime` | `mkfs.xfs` |
| F2FS | 3.9 TiB with 4 KiB blocks | No practical limit | `max_file_blocks()` |
| UBIFS | 2 TiB | No practical limit | `key_max_inode_size()` |
| SquashFS, JFFS2 | 8 EiB, 4 GiB | 2106 | 32-bit seconds |
| FAT32 | 4 GiB - 1 | 2107 | format |
| exFAT | 8 EiB | 2107 | format |

::: notes
`s_time_max` and `s_time_min` hold the range of each superblock. `timestamp_truncate()` clamps a later date to the limit, silently. At mount, the kernel warns when a writable filesystem expires within 30 years or so: look for "supports timestamps until" in the kernel log.

`s_maxbytes` holds the largest file. `write()` beyond it returns EFBIG.

8 EiB is `MAX_LFS_FILESIZE` on 64-bit machines. On 32-bit machines with 4 KiB pages, the page cache index limits every filesystem to 16 TiB.

Find the date problem in the build, not in the field: `dumpe2fs -h rootfs.img | grep 'Inode size'`.
:::

## Reference: commands to identify and inspect

```sh
cat /proc/filesystems             # types registered now; nodev = no device
findmnt -o TARGET,FSTYPE,OPTIONS  # what is mounted, with options in effect
blkid /dev/vda; wipefs /dev/vda   # signature on a device
stat -f /data                     # statfs(): type, block size, free space
dumpe2fs -h /dev/vda              # ext4 superblock: features, inode size
xfs_info /mnt                     # XFS geometry and features
btrfs filesystem usage /mnt       # Btrfs space by profile
dump.f2fs -i 3 /dev/vda           # F2FS: superblock, checkpoint, inode 3
dump.erofs -s root.erofs          # EROFS: superblock and statistics
unsquashfs -s root.sqfs           # SquashFS: superblock
filefrag -v file                  # extents of a file, through FIEMAP
```

::: notes
None of these commands writes to the filesystem. `wipefs` without options only lists signatures; with `-a` it erases them, so take care with the history of your shell.

`/proc/filesystems` lists built-in types and loaded modules only. `mount` loads a module on demand through the alias `fs-<type>`, which `MODULE_ALIAS_FS()` creates. A type that is absent may therefore still work.

`stat -f` prints a magic number for types that it does not know. The constants are in `include/uapi/linux/magic.h`.

For a damaged volume, copy the device first (`ddrescue`), then run the repair tool on the copy. Repair tools change data, and some mistakes cannot be undone.
:::
