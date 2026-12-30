# Lab 18: complete the kernel port of tinyfs

**Objective.** Fill five gaps in a kernel module until one disk image works with both versions
of tinyfs, in turns, and lockdep has nothing to say.

**Time.** 60 minutes. **Environment.** The lab VM with the debug kernel (KASAN, lockdep). Never
load this module on your workstation.

## Start

`start/` holds `map.c`, `file.c`, and `inode.c` with `TODO` comments. The Makefile copies the other
files from `src/07-tinyfs-kernel/step4`.

```sh
docker/lab/run.sh 'sh labs/lab18/check.sh labs/lab18/start'
```

The check stops at the first group that fails. After an oops, read the log of the VM in
`build/vm/last/dmesg.log`: the first report counts, the others are consequences.

## Steps

1. **`tinyfs_get_block()`** in `map.c`: fill a hole. Before you write it, list what another task
   can do between `up_read()` and `down_write()`.
2. **`tinyfs_setsize()`** in `file.c`: the order is the exercise. Write it as four lines of text
   first.
3. **`tinyfs_evict_inode()`** in `inode.c`: the work of the last FORGET.
4. **`tinyfs_fsync()`** in `file.c`: the check cuts the power of ramblk after your `fsync()`.
5. **Lock order** in `tinyfs_truncate_blocks()`, `map.c`: all functional tests pass, and lockdep
   reports a possible deadlock. Name the two call chains before you correct it.

## Expected result

```
PASS: lab 18
```

## Questions

1. In task 2, what can go wrong when the blocks are freed before `truncate_setsize()`?
2. In task 3, why is the inode number freed last?
3. In task 4, the test also calls `fsync()` on the directory. Remove that call from the check:
   what is lost, and is it an error of tinyfs?
4. In task 5, the test never hung. Which two call chains does lockdep combine? Can they really meet
   on one file, or does an outer lock separate them? Would you keep the code in that case?
5. The FUSE version has one lock and no such problem. What did the port gain for this risk?
