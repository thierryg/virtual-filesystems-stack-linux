# Solution for lab 06

`fscompare.py` is the complete script. The three functions of the exercise:

- `ext4()` fills the image with `mke2fs -d`, without a mount, in a file slightly larger than the tree. When the tree does not fit, `mke2fs` fails and the script tries again with 2% more. The obvious method, a large image followed by `resize2fs -M`, does not work well: on this tree, `resize2fs` 1.47.2 answered "Nothing to do!" for an image that was 30% free.
- `mount_times()` drops the caches before each mount. Otherwise the superblock and the first metadata blocks come from the page cache of the block device, and every format looks the same.
- `random_reads()` calls `posix_fadvise(POSIX_FADV_RANDOM)`, so that read-ahead does not hide the cost of one read. The offsets are aligned to 4 KiB, so that a read never touches two pages.

## Answers

1. SquashFS compresses a fixed input of 128 KiB. To return 4 KiB, it reads and decompresses the whole compressed block. `mksquashfs -b 16K` reduces the cost of each read. The image grows, because the compressor sees less context, and the block lists grow too.
2. SquashFS has a fixed input and a variable output, so a compressed block starts at any byte and can cross device blocks. EROFS has a fixed output, the physical cluster, aligned on a filesystem block: one read of one cluster is enough. That is why the EROFS row with 4 KiB clusters reads the least of the compressed formats.
3. A read-write mount writes: ext4 updates the superblock and starts the journal thread and the lazy initialization of inode tables, F2FS can write a checkpoint. Those writes would run during the read tests. Orphan cleanup and journal replay would also appear in the mount time after a crash.
4. F2FS reserves areas for its checkpoint, SIT, NAT, and SSA, and keeps segments in reserve for garbage collection. The script formats the whole file of 1.5 times the tree plus 128 MiB. The fixed part is large on a small volume and small on 64 GB: compare `used_bytes` in the JSON file, not only the size of the image.
5. EROFS or SquashFS, with dm-verity. The sequential read of all files matters least, because a boot reads few files, in small pieces. The mount time also matters little: it is a small part of a boot. The random read, the image size, and the time to write the image during the update decide.
6. The disk of the VM is a file on the host: its latency is not that of eMMC, and its bytes per read cost almost nothing. On a slow device, reading fewer bytes wins; on a slow CPU, decompressing less wins. The CPU of the VM is also many times faster than an embedded one. Only the sizes and the device bytes for each read transfer to your board.
