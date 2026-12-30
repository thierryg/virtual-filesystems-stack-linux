# Lab 13: Apply five optimizations, one at a time

**Objective**: apply five optimizations, and prove or reject each one with a before and an after. Say what each one costs in durability.

**Time**: 45 minutes. **Environment**: lab VM, performance kernel. The lab formats `/dev/nvme0n1`, an empty test disk of the VM.

```sh
VM_KERNEL=perf docker/lab/run.sh
cd labs/lab13
```

## The program

`start/reclog.c` writes a log of 128-byte records: one `write()` and one `fdatasync()` for each record. Prepare the disk and take the baseline:

```sh
gcc -Wall -O2 -o /tmp/reclog start/reclog.c
mkfs.ext4 -q /dev/nvme0n1 && mount /dev/nvme0n1 /mnt
cat /sys/block/nvme0n1/stat; time /tmp/reclog /mnt/log 512; cat /sys/block/nvme0n1/stat
```

Field 5 of `stat` counts completed writes, field 7 sectors written, and field 16 flushes.

## Steps

For each step, write one line of this table **before** you run: the hypothesis. Then fill in the rest, from three runs.

| Step | Hypothesis | Before | After | Spread | A crash can lose |
|---|---|---|---|---|---|

1. **Larger writes.** Add `-n` (no `fdatasync()` except at the end) and `-b BYTES`, a buffer in the program. Compare 128 bytes with 64 KiB for 100,000 records. Count the system calls with `strace -f -c`.
2. **Group commit.** Add `-g RECORDS`: one `fdatasync()` for a group. Compare 1, 8, and 64. Count the flushes.
3. **Preallocation.** Add `-p`: `fallocate()` of the whole file. Then add `-z`: write zeros over the whole file first. Compare the KiB written. Which variant removes the journal write from some commits, and which from all?
4. **Readahead.** Put a `dm-delay` device with 2 ms for each read under the filesystem. Scan a file of 64 MiB with `read_ahead_kb` at 16, 128, and 1024. Drop the page cache before each scan.
5. **Dirty limits.** Create a null_blk device of 100 MB/s. Write 256 MiB to it with `dd`. Watch `Dirty` and `Writeback` in `/proc/meminfo`. Measure the time to flush the rest at the end. Repeat with `vm.dirty_bytes` at 32 MiB and `vm.dirty_background_bytes` at 8 MiB.

## Expected result

- Each step changes its counter by a large factor: system calls, flushes, KiB written, reads, dirty memory.
- Step 1 changes the system calls and *not* the writes to the disk. Keep that in your table: a null result is as useful as the others.
- `sh labs/lab13/check.sh` runs the solution and checks the counters.

The times come from an emulated disk on a shared host. Compare cases with each other; do not compare them with a real device.

## Questions

1. Step 1 makes far fewer system calls. Did the number of writes to the disk change? Why?
2. After step 2 with `-g 64`, the program prints "saved" after each record. Is that correct?
3. Why does `fallocate()` alone not remove the journal write from every commit?
4. In step 4, which workload would become slower with 1024 KiB?
5. With the lower dirty limits, does `dd` finish earlier or later? Is the data safe earlier or later?
