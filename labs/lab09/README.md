# Lab 09: Read-only root with dm-verity and overlayfs

**Objective.** Build the storage stack of a secure embedded root file system, use it as a root directory, and show that the kernel rejects a modified block.

| | |
|---|---|
| Time | 45 minutes |
| Environment | Lab VM, debug kernel. The lab erases `/dev/vda`. |
| Module | 09, Mounting local filesystems |

```text
vda1 system --+
              +-- dm-verity --- EROFS, read-only --- lowerdir --+
vda2 hash   --+                                                 +-- overlayfs --- /mnt/root
vda3 data   ------------------- ext4, writable ----- upperdir --+
```

## Steps

1. Start the VM: `docker/lab/run.sh`, then `cd labs/lab09/start`.
2. Read `secure-root.sh`. The `build`, `enter`, and `close` commands are complete. Run `sh secure-root.sh build` and find the root hash in the output.
3. Complete the four TODO items of `open`: the verity device, the EROFS mount, the writable layer, and the overlay.
4. Run `sh secure-root.sh open`, then list the stack with `findmnt -R /mnt` and `lsblk /dev/vda`.
5. Write to `/mnt/root/etc/release`. Find where the new file is stored. Run `sh secure-root.sh enter sh` and look around: this shell cannot see the old root.
6. Close, open again, and check your change. Repeat with `open tmpfs`.
7. Complete `corrupt`: change one byte of `usr/share/calibration.txt` on `/dev/vda1`, while the stack is closed. Then open the stack and read the file.
8. Read `dmesg` and `dmsetup status vroot`. Read another file.
9. Run the check: `LAB_DIR=start sh ../check.sh`.

## Expected result

- The merged view is writable. The EROFS image never changes.
- The read of the modified file fails with `Input/output error`. The kernel log names the data block. The rest of the image stays readable.

## Questions

1. The stack mounts without an error after the corruption. Why?
2. An attacker modifies `/dev/vda1` and rebuilds the hash tree on `/dev/vda2`. What stops the attack?
3. An attacker writes a new `bin/sh` to `upper/` on `/dev/vda3`. Does dm-verity detect it? Propose two solutions.
4. Why must `upperdir` and `workdir` be on the same file system?
5. What happens with `veritysetup open --restart-on-corruption`, and when is it a bad choice?
