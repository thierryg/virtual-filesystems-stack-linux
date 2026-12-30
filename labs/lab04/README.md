# Lab 04: dirty pages, writeback, and `fsync()`

**Objective:** draw the amount of dirty memory during a large write, find the device flush in the trace of an `fsync()`, and write a durable replace.

**Time:** 45 minutes. **Module:** 4.

## Environment

The lab VM with the **perf** kernel, in `/work`. The lab formats `/dev/vda`.

```sh
VM_KERNEL=perf docker/lab/run.sh
mkfs.ext4 -q -F /dev/vda; mkdir -p /mnt/lab04; mount /dev/vda /mnt/lab04
```

## Steps

1. Write 768 MiB with a background threshold of 32 MiB and a limit of 96 MiB, while the counters are sampled:

   ```sh
   sh labs/lab04/start/dirty-run.sh /mnt/lab04/big /tmp/dirty.csv
   python3 labs/lab04/start/plot.py /tmp/dirty.csv
   ```

2. Find on the graph when the flusher starts and when the writer is slowed. Run it again with limits of 200 and 600 MiB (`dirty-run.sh FILE CSV 200 600`). Predict the shape first.
3. Trace one small write with `fsync()`:

   ```sh
   sh src/11-tracing/writeback-events.sh /mnt/lab04/small 64
   ```

   In the block events, the letters after the device number are the operation: `W` write, `S` synchronous, `M` metadata, `F` flush (first letter) or FUA (after `W`). Find the data, the journal blocks, and the commit block.
4. Do the same without `fsync()` (`-n`). It takes about 40 seconds. Which process writes the data now?
5. Complete `start/durable.c` so that a power loss leaves the old or the new content, never an empty file. Check the order of the calls:

   ```sh
   strace -e trace=openat,write,fsync,renameat labs/lab04/start/durable /mnt/lab04 conf new
   ```

## Expected result

The sum of dirty and writeback memory stays near or below the limit. The trace of `fsync()` contains a request with an `F`. `strace` shows write, fsync, rename, fsync, in this order.

Check the solution with `sh labs/lab04/check.sh`.

## Questions

1. Why is the "writeback" part of the graph large during the whole write?
2. In step 3, which process sends the commit block?
3. What happens to the `F` requests if the device says that it has no volatile cache?
4. Why does `durable.c` sync the directory after the rename, and not before?
