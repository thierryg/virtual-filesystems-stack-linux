# Lab 08: Mount with the file-descriptor API, then test propagation

**Objective.** Run each step of the mount API by hand, read the messages of the driver, and predict where a new mount appears when several namespaces exist.

**Time.** 35 minutes. **Environment.** The lab VM (`docker/lab/run.sh`), as root, in `/work`. `/dev/vda` is an empty disk that you can erase.

## Part A — One mount, five system calls

1. Build the tools and create a filesystem.

   ```sh
   make -C src/09-mount-api && export PATH=$PATH:/work/src/09-mount-api
   mkfs.ext4 -q /dev/vda && mkdir -p /mnt/a /mnt/b
   ```

2. Mount it, and match each printed line with a slide of module 08: `newmount -v -t ext4 /dev/vda /mnt/a`
3. Make the driver speak. Which call fails in each case, and which message explains it?

   ```sh
   newmount -t ext4 -o data=fast /dev/vda /mnt/b
   newmount -t ext4 -o colour=red /dev/vda /mnt/b
   newmount -t ext4 -x /dev/vda /mnt/b
   newmount -t ext4 /dev/vdz /mnt/b
   ```

4. Create a read-only view of the same superblock: `newmount -t ext4 -a ro /dev/vda /mnt/b`. Try to write through both paths. Compare the two lines of `/proc/self/mounts` with the two lines of `/proc/self/mountinfo`.
5. Count the superblocks and the mounts of `/dev/vda` with column 3 of `mountinfo`.

## Part B — Propagation

6. Complete the four `TODO` lines of `start/propagation.sh`. The script creates three mounts, `shared`, `slave`, and `private`, then a second mount namespace. It mounts one tmpfs from each side and prints who sees it.
7. Before you run it, fill in this table.

   | Mount | Host mount visible in the child | Child mount visible in the host |
   |---|---|---|
   | shared | ? | ? |
   | slave (in the child) | ? | ? |
   | private | ? | ? |

8. Run it: `sh labs/lab08/start/propagation.sh`

## Expected result

Part A: every failed command prints one `kernel:` line that names the cause. Part B: the script prints the three lines of your table, with `yes` or `no`.

## Questions

1. `newmount -n` creates a mount and drops it. Why does `findmnt` never show it?
2. In step 4, why does `/proc/self/mounts` say `ro` for `/mnt/b`, while the last part of its `mountinfo` line says `rw`?
3. A container runtime makes `/` a recursive slave before it prepares the root of the container. What would happen if it left `/` shared?
4. Why can `umount /mnt/a` succeed while the disk stays in use?
