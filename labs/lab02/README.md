# Lab 02: the life of a deleted, open file

**Objective:** show that the space of an unlinked file comes back only after the last `close()`, and see the kernel functions that release it.

**Time:** 30 minutes. **Module:** 2.

## Environment

The lab VM, either kernel, in `/work`. The lab formats `/dev/vda`.

```sh
mkfs.ext4 -q -F /dev/vda; mkdir -p /mnt/lab02; mount /dev/vda /mnt/lab02
```

## Steps

1. Read `start/holder.c`. It creates a 64 MiB file and prints the free space of the filesystem.
2. Complete the two `TODO` parts: `unlink()`, then `dup()` and `close()`. Before you run it, write down the free space that you expect after each step.
3. Build and run:

   ```sh
   make -C labs/lab02/start && labs/lab02/start/holder /mnt/lab02
   ```

4. Run it with a pause, in the background:

   ```sh
   mkfifo /tmp/go
   labs/lab02/start/holder /mnt/lab02 pause < /tmp/go &
   exec 9> /tmp/go
   ```

   While it waits: list `/proc/PID/fd`, copy the file from there, and try `umount /mnt/lab02`.
5. In the same state, start the trace, wait for its "Attached" message, then release the program:

   ```sh
   bpftrace labs/lab02/start/lifetime.bt holder &
   echo go >&9
   ```

## Expected result

The free space does not change at `unlink()` or at the first `close()`. It increases by 64 MiB at the last `close()`. The trace shows `evict` with `i_nlink 0`, then `ext4_evict_inode` and `ext4_truncate`.

Check the solution with `sh labs/lab02/check.sh`.

## Questions

1. Which reference count did `dup()` increase?
2. Which error does `umount` return in step 4, and which object holds the mount?
3. After `unlink()`, how can the kernel still find the inode if a crash happens now?
4. Replace the last `close()` with `mmap()` of the file, then `close()`. When does the space come back?
