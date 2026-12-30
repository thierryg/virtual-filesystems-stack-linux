# Lab 07: a block driver under ext4

**Objective.** Build ramblk, put ext4 on it, verify the data with fio, and observe what a flush, a power cut, and a lost command do.

**Time.** 45 minutes. **Module.** 07. **Code.** `src/08-ramblk-kernel/ramblk.c`.

## Environment

Work in the lab VM only: `docker/lab/run.sh` opens a shell in `/work`. Never load ramblk on your own machine. The debug kernel is slow on purpose: do not compare its speed with a real device.

Files in debugfs, in `/sys/kernel/debug/ramblk0/`:

| File | Use |
|---|---|
| `stats` | Counters: requests by type, sectors, doorbells |
| `power` | Write 0 to cut the power, 1 to restore it |
| `drop` | Write N to lose the next N commands |

## Steps

1. **Build and load.** Read the limits that the driver declared.

   ```sh
   make -C src/08-ramblk-kernel
   insmod src/08-ramblk-kernel/ramblk.ko size_mb=256 wcache=1
   grep . /sys/block/ramblk0/queue/{write_cache,fua,scheduler,max_hw_sectors_kb}
   ls /sys/block/ramblk0/mq/
   ```

2. **Format, mount, verify.**

   ```sh
   mkfs.ext4 -q /dev/ramblk0 && mkdir -p /mnt/ramblk && mount /dev/ramblk0 /mnt/ramblk
   fio --name=v --directory=/mnt/ramblk --size=64M --rw=randwrite --bs=4k \
       --ioengine=io_uring --iodepth=16 --direct=1 --verify=crc32c --do_verify=1
   cat /sys/kernel/debug/ramblk0/stats
   ```

   Compare `doorbell` with `read` + `write`.

3. **Count flushes.** Predict the change of `flush` and `fua` for one `fsync()` of a new file. Then measure.

   ```sh
   grep -wE 'flush|fua' /sys/kernel/debug/ramblk0/stats
   echo hello > /mnt/ramblk/a ; sync /mnt/ramblk/a
   grep -wE 'flush|fua' /sys/kernel/debug/ramblk0/stats
   ```

   Do it again after `rmmod ramblk` and a load with `wcache=1 fua=0`, then with `wcache=0`.

4. **Lose a command.** Load with `timeout_ms=1000`, write 1 to `drop`, and read one block with `dd iflag=direct`. Look at the message of `dd` and at `dmesg`.

5. **Cut the power.** Complete `labs/lab07/start/crash.sh`: one file with `fsync()`, one without, a power cut, a new mount. Predict which file survives.

6. Test everything: `sh labs/lab07/check.sh` from `/work`.

## Expected result

- fio reports no verify error, and `e2fsck -fn` finds no error.
- With `wcache=0`, the `flush` counter stays at 0.
- The lost command ends after about one to two seconds with "Connection timed out".
- After the power cut, the synced file is there, and the filesystem is consistent.

## Questions

1. With `wcache=0`, a program calls `fsync()`. Which function removes the flush?
2. Why does `fua=0` give more flushes than `fua=1` for the same `fsync()`?
3. What would happen if you removed `.commit_rqs` from `ramblk_mq_ops`?
4. `ramblk_timeout()` and the timer can run at the same time. What makes sure that the request ends once?
5. The kernel prints errors during the `umount` after the power cut. Why can ext4 still mount the device afterwards?
6. Why does ramblk allocate all its memory at load time?
