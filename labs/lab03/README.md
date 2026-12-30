# Lab 03: the price of a path lookup

**Objective:** measure lookups with a cold, a warm, and a negative dentry, and explain the difference with a trace.

**Time:** 40 minutes. **Module:** 3.

## Environment

The lab VM with the **perf** kernel, in `/work`. Numbers from the debug kernel are not usable. The lab formats `/dev/vda`.

```sh
VM_KERNEL=perf docker/lab/run.sh
mkfs.ext4 -q -F /dev/vda; mkdir -p /mnt/lab03; mount /dev/vda /mnt/lab03
```

## Steps

1. Read `start/lookup.c`. `measure()` looks up 1000 names once each with `statx()` and prints the median and the 99th percentile.
2. Complete `main()`: four measurements, each with the caches in the right state. `drop_caches()` empties the page cache, the dentry cache, and the inode cache.
3. Build and run. Fill in this table from your own run:

   | Case | Median (ns) | p99 (ns) |
   |---|---|---|
   | cold, file exists | | |
   | warm, file exists | | |
   | first miss, no such file | | |
   | negative dentry | | |

4. Read `/proc/sys/fs/dentry-state` before and after. The fifth number counts unused negative dentries. The program drops the caches when it starts, so the number starts again from almost zero.
5. Count the lookups by mode:

   ```sh
   bpftrace src/11-tracing/dcache-lookups.bt -c 'labs/lab03/start/lookup /mnt/lab03' lookup
   ```

6. Look at the distribution, not only at the median:

   ```sh
   bpftrace src/11-tracing/open-latency.bt -c 'find /usr -type f -exec head -c 1 {} +' head
   ```

## Expected result

A cold lookup is slower than a warm one, and a first miss is slower than a negative dentry. After the run, about 1000 negative dentries are in the cache. At least 2000 lookups finish in RCU mode.

Check the solution with `sh labs/lab03/check.sh`.

## Questions

1. The 99th percentile of the cold case is far from its median. Why?
2. Why is the first miss so cheap compared with a device access?
3. Which `drop_caches` value is needed for a cold lookup: 1, 2, or 3?
4. What would change if each lookup used a path with ten components instead of one?
