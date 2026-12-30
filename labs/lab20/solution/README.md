# Lab 20: answers

The numbers come from one run of `check.sh` in the lab VM, on the performance kernel, with the delays of the model (write 5 ms, flush 25 ms). Yours differ; the order does not. `where.bt` in this directory prints the time per system call, per layer.

## Map

```text
/mnt/gw/root                overlay
  lower  /mnt/gw/ro         EROFS on vda1, read-only
  upper  /mnt/gw/rw/upper   ext4 on dm-0 "emmc" (dm-delay) on vda2
/mnt/gw/root/srv/share      nfs4, 10.9.0.1:/
```

A record goes through `write()`, overlayfs, the page cache of the ext4 file, then `fsync()`: overlayfs, `ext4_sync_file()`, the ext4 journal, dm-delay, virtio-blk.

## Diagnosis and changes

| Report | Layer and evidence | Change | Result |
|---|---|---|---|
| 1 | overlayfs: `ovl_copy_up_flags()` holds 129 ms of the 179 ms spent in `openat()` | Do not ship the log in the image, or use a new file | The copy-up disappears. The first cycle goes from 183 ms to 55 ms: a normal, still late, cycle |
| 2 | ext4 and the device: `fsync()` is more than 90% of the time in system calls, and the same time is in `ext4_sync_file()` | See the next table | |
| 3 | NFS client: state D, `rpc_wait_bit_killable`, below `nfs4_file_open()` | Read the settings in another thread, keep the last value | Longest cycle: 3313 ms before, 1.1 ms after |

| Log policy | Median | p99 | Late cycles | Lost at a power cut |
|---|---|---|---|---|
| `every`: append and `fsync()` | 66.1 ms | 137.7 ms | 100 of 100 | Nothing that `fsync()` confirmed |
| `overwrite`: fixed file and `fdatasync()` | 34.5 ms | 67.1 ms | 100 of 100 | Same guarantee |
| `thread`: `fsync()` each second | 0.4 ms | 5.7 ms | 0 of 100 | About the last second |

**Recommendation.** Policy `thread` for normal records, settings in the background, and no log in the image. For the few records that must survive, such as an alarm, a separate file with `fdatasync()`, written by a thread that is not the control loop. Mount the data partition apart from the overlay, so that logs never go through a copy-up.

## Questions

1. `openat()` with a write flag. overlayfs copies the whole file to the upper layer before the first write is possible, and syncs it. With `metacopy=on`, only the data waits until an open for writing, so it does not help here.
2. The file grows, so its size and block map change. `fsync()` writes the data, then a journal transaction, and the commit block needs a flush before it and must itself be durable. The device receives several commands. With a preallocated file and `fdatasync()`, no metadata changes, and one write and one flush remain.
3. The NFSv4 server gave the client a read delegation. While the client holds it, `open()` is answered locally. The change of the settings recalls the delegation, and the next `open()` needs the server. Such a fault appears "sometimes", which is the worst kind.
4. No. With `soft`, the loop stops until the timeout, then gets an error. For writes, `soft` can lose data. The correction is in the design: the control loop must not depend on the network.
5. No storage system gives that. A record is safe when `fsync()` has returned; between the event and this moment, it exists only in memory. Ask how many milliseconds of records can be lost, and how much energy the board stores when the supply fails. Then choose the policy.
