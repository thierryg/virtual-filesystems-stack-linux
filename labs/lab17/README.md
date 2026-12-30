# Lab 17: complete tinyfs in user space

**Objective.** Fill four gaps in a FUSE server until a differential test and an independent
consistency checker accept it.

**Time.** 40 minutes. **Environment.** The lab VM, with the debug kernel.

## Start

`start/disk.c` and `start/server.c` compile, but four functions are incomplete. Search for
`TODO`. The format is described in `src/04-tinyfs-common/README.md`, and the structure of the
server in `src/05-tinyfs-fuse/README.md` (its sources are the solution: do not look yet).

```sh
docker/lab/run.sh 'sh labs/lab17/check.sh labs/lab17/start'
```

The check stops at the first group of tests that fails, so it is also your progress meter.

## Steps

1. **`tfs_map()`** in `disk.c`: from a block of the file to a run of blocks of the disk. Without
   it, every file and every directory looks empty.
2. **`tfs_truncate()`** in `disk.c`: free the blocks after the new size, and clear the end of the
   last one.
3. **`drop_link()`** in `server.c`: when is an unlinked inode freed? Write the answer as a
   sequence LOOKUP, OPEN, UNLINK, WRITE, RELEASE, FORGET before you write the code.
4. **`do_rename()`** in `server.c`: the link counts of the parents when a directory moves.

To work on one case by hand, start a shell with `docker/lab/run.sh`, then:

```sh
make -C src/04-tinyfs-common && make -C labs/lab17/start SAN=1
src/04-tinyfs-common/mkfs.tinyfs -s 64M /tmp/t.img
mkdir -p /mnt/t && labs/lab17/start/tinyfs-fuse /tmp/t.img /mnt/t -d 2> /tmp/log &
python3 src/04-tinyfs-common/tinyfsck.py --dump /tmp/t.img      # after umount /mnt/t
```

When the differential test fails, it prints its seed and the number of the operation. Run it
again with `--trace` and the same seed: the last lines are the sequence that you have to explain.

## Expected result

```
PASS: lab 17
```

## Questions

1. Remove the call of `tfs_zero()` from your `tfs_truncate()`. Which of the two tools finds the
   error first, and why?
2. Why does `op_destroy()` look for inodes without a name?
3. The test runs with a timeout of 0, with 1 s, and with 3600 s plus the writeback cache. Which
   of the three would hide an error in `tfs_map()`?
4. The checker shares no code with the server. What kind of error would a checker that uses
   `disk.c` miss?
