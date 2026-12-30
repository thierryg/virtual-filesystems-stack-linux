# mirrorfs

A loopback filesystem on the libfuse high-level API, with statistics for each operation.

`mirrorfs -o root=DIR[,OPTIONS] MOUNTPOINT`

| Option | Effect |
|---|---|
| `root=DIR` | Directory to mirror (required) |
| `writeback` | FUSE writeback cache: the kernel delays and merges writes |
| `direct` | `FOPEN_DIRECT_IO`: no page cache |
| `direct_mmap` | With `direct`, allow shared `mmap()` (Linux 6.6 or later) |
| `keep` | Keep cached data and listings across `open()` |
| `timeout=SEC` | Entry and attribute timeout, 1.0 by default |
| `nosplice` | Copy instead of `splice()` on `/dev/fuse` |
| `stats=FILE` | Write the statistics to `FILE` at unmount |

```sh
make && mkdir -p /mnt/m && ./mirrorfs -o root=/srv /mnt/m
getfattr --only-values -n user.mirrorfs.stats /mnt/m     # live statistics
setfattr -n user.mirrorfs.reset /mnt/m                   # back to zero
```

`avg_us` is the time inside the handler. For `read`, the data moves after the handler returns, so the number covers only the description of the transfer.

| Script | Shows |
|---|---|
| `test.sh` | Functional test in five cache modes |
| `case-mmap.sh` | Shared `mmap()` fails with ENODEV under `direct` |
| `case-hardlink.sh` | Two names of one file disagree with the writeback cache |

Limits: every operation runs with the server's credentials, extended attributes of the lower files are not visible, and hard links appear as separate inodes in the kernel (`case-hardlink.sh`).
