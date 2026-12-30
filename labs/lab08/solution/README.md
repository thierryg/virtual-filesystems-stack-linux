# Lab 08 — Solution

`propagation.sh` is the completed script. `check.sh` runs it, after the commands of part A.

**Step 3.** The unknown option and the bad value fail in `fsconfig(SET_STRING)`: the driver refuses each parameter by name before it reads the disk. `-x` fails in `fsconfig(CMD_CREATE_EXCL)` with `EBUSY`, because a superblock for the device exists. The missing device also fails at creation: `get_tree_bdev_flags()` resolves the source, not `fsconfig()`.

**Step 4.** Both mounts have the same device number, so they share one superblock.

**Step 7.**

| Mount | Host mount visible in the child | Child mount visible in the host |
|---|---|---|
| shared | yes | yes |
| slave (in the child) | yes | no |
| private | no | no |

## Answers

1. The mount lives in an anonymous mount namespace, created by `fsmount()`. No process is in it, so no `/proc/PID/mountinfo` lists it. `close()` unmounts it through `dissolve_on_fput()`.
2. `show_vfsmnt()` calls `__mnt_is_readonly()`, which combines the mount and the superblock: a single `ro` is enough to refuse a write. `show_mountinfo()` prints the two states separately.
3. Every mount made for the container would propagate to the host, and an unmount in the container would propagate too. `MS_REC|MS_SLAVE` keeps host mounts, such as a USB key, visible in the container, and stops the other direction.
4. The superblock lives as long as one mount, or one open file, refers to it. `/mnt/b` still holds it, and so does a mount in another namespace.
