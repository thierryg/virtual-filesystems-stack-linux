# tinyfs in user space

`tinyfs-fuse IMAGE MOUNTPOINT [-f] [-d] [-s] [-o OPTIONS]`, on the libfuse 3 low-level API.
The disk format is in `../04-tinyfs-common/README.md`.

| File | Role |
|---|---|
| `tinyfs.h` | Interface between the two halves |
| `disk.c` | The filesystem: `tfs_open()`, `tfs_iget()`, `tfs_map()`, `tfs_map_create()`, `tfs_truncate()`, `tfs_dir_*()`. No FUSE here |
| `server.c` | The FUSE operations `op_*()`, `nlookup` counters, options, main loop |

| Option | Effect |
|---|---|
| `ro` | Open the image and mount read-only |
| `timeout=SECONDS` | Entry and attribute timeout, 1.0 by default |
| `keep_cache` | Keep cached pages across `open()` |
| `writeback` | Enable the FUSE writeback cache |

```sh
make
../04-tinyfs-common/mkfs.tinyfs -s 64M /tmp/t.img
mkdir -p /mnt/t && ./tinyfs-fuse /tmp/t.img /mnt/t
cp -r /etc /mnt/t; fusermount3 -u /mnt/t
../04-tinyfs-common/tinyfsck.py --strict /tmp/t.img
```

Design choices:

- The FUSE node ID is the tinyfs inode number. Number 1 is the root for both.
- An inode is freed when it has no name **and** the kernel has forgotten it (`forget_one()`).
- The metadata areas are mapped with `mmap()`; `fsync()` on the image writes data and metadata.
- One read-write lock protects everything. The kernel port replaces it with finer locks.
- The access time is stored at creation and by `utimensat()`, not updated by reads.
