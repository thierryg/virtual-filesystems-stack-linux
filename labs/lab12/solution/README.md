# Lab 12 — Solution

`mntparse.c` is the completed parser. `lsmnt -q` in `src/09-mount-api` prints the same fields from `statmount()`.

**Step 2.** `awk` counts fields. The type is field 9 only when there is exactly one optional field, and `awk` merges the two spaces that surround an empty source.

**Step 5.** `poll()` reports that the table changed, and nothing else. fanotify reports one event per mount with its unique ID. For a detach event the mount is gone, so `statmount()` cannot describe it: keep your own table, indexed by the unique ID.

## Answers

1. The kernel writes a space in a name as `\040`. A space in the file is therefore always a delimiter, and a lone `-` can only be the separator.
2. The mount with an empty source, `/mnt/hard/empty`: `strtok()` merges consecutive delimiters, so the superblock options become the source.
3. The unique ID of `statmount()` and of `STATX_MNT_ID_UNIQUE`. The first field of `mountinfo` can be reused as soon as a mount is freed.
4. Mounts that are not reachable from the root directory of the process. On Linux 7.4 this is at least the nullfs mount at the bottom of the namespace, and after `chroot()` every mount outside the new root. `show_mountinfo()` skips them, and `listmount(LSMT_ROOT)` does too.
