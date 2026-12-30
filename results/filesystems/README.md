# Raw results of lab 06

| File | Content |
|---|---|
| `lab06.json` | Every sample of `labs/lab06/solution/fscompare.py`, performance kernel |
| `atomic-probe.txt` | `labs/lab06/extra/atomic_probe.py` on the three disks of the VM, debug kernel |

## System

| | |
|---|---|
| Kernel | 7.4.0-perf, x86_64 (`atomic-probe.txt`: 7.4.0-debug) |
| VM | QEMU with KVM, 4 virtual CPUs, 6 GiB of RAM |
| Host CPU | 13th Gen Intel Core i7-1360P |
| Disk | `/dev/vda`: virtio-blk, sparse raw file of 2 GiB on the host, `cache=none`, scheduler `none` |
| Tools | e2fsprogs 1.47.2, f2fs-tools 1.16.0, erofs-utils 1.8.6, squashfs-tools 4.6.1 |
| Tree | 5621 files, 491.5 MiB, half of it in one tar file |

Command, from the root of the repository:

```sh
VM_MEM=6G VM_KERNEL=perf VM_TIMEOUT=1500 VM_NAME=lab06 docker/lab/run.sh \
    'python3 labs/lab06/solution/fscompare.py --limit 256 --runs 10 --repeat 3 --count 2000 -o out/lab06.json'
```

## What you can use

- **Valid**: `image_bytes`, `used_bytes`, `read_disk_bytes`, `rand_disk_bytes`, `same_content`. They do not depend on the load. Two runs gave the same values.
- **Use with care**: every time (`mount_ms`, `walk_ms`, `read_s`, `rand_p50_us`, `rand_p99_us`, `build_s`). The host was quiet, but its disk is shared: the ext4 read rate changed from 490 to 327 MiB/s between two runs. Only a factor of two or more means something.
- SquashFS is built with `SQUASHFS_FILE_DIRECT` and `SQUASHFS_COMPILE_DECOMP_MULTI_PERCPU`, as distributions do.
