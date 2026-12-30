# tinyfs in the kernel

One module, `tinyfs.ko`, in four steps. It uses the disk images of `mkfs.tinyfs` and of the FUSE
version (`../04-tinyfs-common/README.md` describes the format), and the interfaces of Linux 7.4.

| Directory | Adds | Files that change |
|---|---|---|
| `step1` | mount, lookup, readdir, read; read-only | all |
| `step2` | create, mkdir, link, unlink, rmdir, rename; bitmaps, writeback of inodes, eviction, clean flag | `alloc.c` is new |
| `step3` | write, truncate, symlink, shared `mmap()` | `file.c`, `namei.c` |
| `step4` | complete `fsync()`, `statfs()`, `sync()`, freeze, remount, `errors=` | `super.c`, `file.c`, `alloc.c` |

| File | Role |
|---|---|
| `tinyfs.h` | In-memory structures, and the lock order |
| `super.c` | Mount API, checks of the super block, clean flag |
| `inode.c` | `tinyfs_iget()`, `tinyfs_check_inode()`, writeback, eviction |
| `alloc.c` | The two bitmaps |
| `map.c` | `tinyfs_get_block()`, truncation |
| `file.c` | Address space operations, size changes, `mmap()`, `fsync()` |
| `dir.c`, `namei.c` | Directory entries; operations on names |

```sh
make                                    # the four steps; one can be loaded at a time
make -C step4 WRONG_LOCK_ORDER=y        # a deliberate error for lockdep: see Module 18
insmod step4/tinyfs.ko
../04-tinyfs-common/mkfs.tinyfs /dev/vda
mount -t tinyfs -o errors=remount-ro /dev/vda /mnt
```

Load it only in the lab VM. The tests are in `tests/`: `tinyfs-kernel.sh`, `tinyfs-interop.sh`,
`tinyfs-crafted.sh`, and `tinyfs-steps.sh`. `bench.sh` compares the performance with the FUSE version,
and `fsync-trace.sh` counts the block requests of `fsync()` in both.

Not supported, on purpose: direct I/O, large folios, `fallocate()`, extended attributes, idmapped
mounts, NFS export, a journal. Reads through the page cache use 4 KiB folios.
