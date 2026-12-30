# Lab 09: solution

`secure-root.sh` is the complete script. `sh ../check.sh` verifies it.

1. dm-verity checks a block when it is read (`verity_map()` and `verity_verify_io()` in `drivers/md/dm-verity-target.c`). The mount reads the superblock and the root directory only, and these blocks are intact.
2. The root hash. It comes from a signed source, such as the kernel command line in a signed boot image, so it does not match the new tree. The first read of a hash block fails. If the root hash is stored next to the data without a signature, nothing stops the attack.
3. No. dm-verity covers the lower layer only, and the upper layer hides it. Solutions: use a tmpfs upper layer, or put the overlay on `/etc` and `/var` only and mount it with `nosuid,nodev,noexec`; authenticate the data partition with dm-crypt and dm-integrity. Overlayfs also has `verity=require`, for the data-only and metacopy cases.
4. overlayfs prepares a file in `workdir`, then renames it to `upperdir`. The rename is atomic only inside one file system. `ovl_get_workdir()` in `fs/overlayfs/super.c` is stricter: it requires the same *mount* and separate subtrees, and otherwise returns `EINVAL`.
5. The kernel restarts the machine at the first corrupted block (`verity_handle_err()`). Without an A/B scheme or a boot counter in the bootloader, a permanent defect then becomes an endless reboot loop.
