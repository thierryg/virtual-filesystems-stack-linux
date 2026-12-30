# Lab 11: Autoload and block a filesystem module

**Objective.** Watch `/proc/filesystems` change when a mount loads a module, then stop that on a product image.

**Time.** 15 minutes. **Environment.** The lab VM, as root, in `/work`. In the lab kernel, ext4 is built in; xfs, btrfs, and f2fs are modules.

## Steps

1. Save the list: `cat /proc/filesystems > /tmp/before`. Is xfs in it? Can this kernel mount xfs?
2. Create an xfs filesystem and mount it: `mkfs.xfs -q -f /dev/vda && mkdir -p /mnt/x && mount /dev/vda /mnt/x`
3. Compare: `diff /tmp/before /proc/filesystems; lsmod`. Where is the new line, and why there?
4. Unmount, run `modprobe -r xfs`, and check that the line disappears.
5. As an ordinary user, load a filesystem module without mounting anything:

   ```sh
   make -C src/09-mount-api
   setpriv --reuid 65534 --regid 65534 --clear-groups unshare --user --map-root-user --mount \
       src/09-mount-api/newmount -v -t btrfs none /mnt
   lsmod | grep btrfs
   ```

6. Complete `start/block-filesystems.conf` so that xfs and btrfs can no longer load by any route, copy it to `/etc/modprobe.d/`, unload both modules, and repeat steps 2 and 5.
7. List what remains reachable: `sh labs/lab11/solution/fs-audit.sh`

## Expected result

Before the change, both modules load on demand. After it, both commands fail with `ENODEV`, and `/proc/filesystems` does not change.

## Questions

1. Step 5 ends with an error. Why is the module loaded anyway?
2. What is the difference between `blacklist xfs` and `install xfs /bin/false`?
3. Name two stronger protections than a `modprobe.d` file.
4. Why does `mount /dev/vda /mnt/x` work without `-t`, although xfs is absent from `/proc/filesystems`?
