# Lab 05: register an empty filesystem type

**Objective.** Write the smallest filesystem that mounts: one superblock, one empty directory, one mount option. Then find out which part of its behavior comes from the VFS.

**Time.** 25 minutes. **Module.** 05.

## Environment

Work in the lab VM only (`docker/lab/run.sh`, without argument, opens a shell in `/work`). Never load these modules on your own machine. The VM works on a copy of the repository: edit on the host, then start the VM again.

## Steps

1. Build and load the starting point. It registers nothing yet.

   ```sh
   cd /work/labs/lab05
   make -C start && insmod start/emptyfs.ko
   grep emptyfs /proc/filesystems || echo "not registered"
   rmmod emptyfs
   ```

2. **TODO 1.** Call `register_filesystem()` and `unregister_filesystem()`. Load the module again. Predict the text in the first column of `/proc/filesystems`, then look. Try a mount: which function returns the error?

3. **TODO 2.** Write `emptyfs_fill_super()`, `emptyfs_get_tree()`, and `emptyfs_init_fs_context()`. The superblock needs a magic number, operations, and a root directory. libfs has all the operations that you need.

   ```sh
   mkdir -p /mnt/empty && mount -t emptyfs none /mnt/empty
   ls -la /mnt/empty
   touch /mnt/empty/file ; mkdir /mnt/empty/dir
   ```

4. **TODO 3.** Add the option `mode=<octal>`. Refuse a value above 0777. Show the option in `/proc/mounts`. Free the option structure on every path: a failed mount, and an unmount.

5. Test the solution: `sh labs/lab05/check.sh` from `/work`.

## Expected result

- `/proc/filesystems` has a line with `nodev` and `emptyfs`.
- The directory is empty and has the mode of the option.
- `touch` and `mkdir` fail, with two different messages.
- `rmmod` fails while the filesystem is mounted, and works after the unmount.

## Questions

1. Why does the line in `/proc/filesystems` start with `nodev`?
2. `touch` and `mkdir` report different errors. Which functions choose them?
3. Mount the filesystem twice. Are the two directories the same? Which line of the code decides?
4. Run `mount -o remount,mode=711 /mnt/empty`. What happens to the option, and why?
5. Who frees the option structure when the mount fails, and who frees it after a successful mount?
