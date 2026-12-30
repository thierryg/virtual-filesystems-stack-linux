# Lab 01: trace one `read()` from the system call to the driver

**Objective:** produce an annotated call graph of one `read()`, and compare a page cache miss with a hit.

**Time:** 30 minutes. **Module:** 1.

## Environment

The lab VM with the perf kernel: `VM_KERNEL=perf docker/lab/run.sh`. The debug kernel works too, but its graph is about 30 times longer, because KASAN records a stack trace for each allocation. Start a shell, or give the commands as an argument. Work from `/work`. The lab formats `/dev/vda`.

## Steps

1. Prepare an ext4 filesystem with a 1 MiB file:

   ```sh
   sh labs/lab01/start/prepare.sh /mnt/lab01
   ```

2. Trace one cold read. `-c` first drops the cached pages of the file:

   ```sh
   sh src/11-tracing/read-graph.sh -c /mnt/lab01/data > /tmp/cold.txt
   wc -l /tmp/cold.txt; less /tmp/cold.txt
   ```

3. Trace the same read again, without `-c`, into `/tmp/warm.txt`. Compare the two sizes.
4. In `/tmp/cold.txt`, find the point where generic code calls ext4 for the first time, then for the second time. Which operation table is used each time?
5. Open `labs/lab01/start/layers.tsv`. Replace each `?` with the layer that owns the function: `vfs`, `fs`, `cache`, `block`, or `driver`. The source map of module 1 helps: search for the file that defines the function.
6. Produce the annotated graph:

   ```sh
   cd labs/lab01/start
   python3 annotate.py layers.tsv /tmp/cold.txt
   python3 annotate.py --summary layers.tsv /tmp/cold.txt
   ```

## Expected result

The summary of the cold read is `vfs > fs > cache > block > driver`. The warm trace has no function of the block layer or of the driver.

Check your environment and the solution with `sh labs/lab01/check.sh`.

## Questions

1. Why does ext4 appear both before and after the page cache?
2. Where does the process sleep in the cold read? How can you see it in the graph?
3. How many bytes does the device read for this 4 KiB request? Why more than 4 KiB?
4. Which functions of the warm trace are only security or permission checks?
