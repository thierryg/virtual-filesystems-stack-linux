---
module: 12
title: /proc/mounts, mountinfo, mountstats, and statmount()
part: III
minutes: 60
slides: 14
labs: lab12
kernel: 7.4
---

## /proc/mounts is a view, and each process has its own

`/proc/mounts` is a symbolic link to `self/mounts`. Three files describe the same mounts:

| File | Mode | Content |
|---|---|---|
| `/proc/PID/mounts` | 0444 | The format of `/etc/fstab`: six fields |
| `/proc/PID/mountinfo` | 0444 | IDs, parent, root, propagation, both sets of options |
| `/proc/PID/mountstats` | 0400 | Statistics that some drivers provide |

The view depends on two things that `open()` captures: the mount **namespace** of the process and its **root directory**. Mounts outside that root are skipped.

::: warning
In a container or after `chroot()`, the file is short, and that is correct. To see what a service sees, read `/proc/PID/mountinfo` with the PID of the service.
:::

::: notes
The link is created by proc_symlink("mounts", NULL, "self/mounts") in fs/proc/root.c. mounts_open_common() in fs/proc_namespace.c takes a reference on the namespace and on the root of the target task, not of the reader. An open descriptor therefore keeps showing the namespace of that task, even after the task exits, and it keeps that namespace alive. There is no ptrace check: any user can read the mounts of any visible process, unless hidepid is set on /proc. mounts and mountinfo also exist for each thread, below /proc/PID/task/TID, because a thread can have its own namespace. A task that has already released its namespace gives EINVAL.
:::

## One line of /proc/mounts has six fields

![D12-1. A line of /proc/self/mounts from the lab VM, and the code that prints each field](../diagrams/svg/D12-1-proc-mounts-line.svg)

::: notes
The line comes from the lab VM. show_vfsmnt() prints it from left to right. The source is mnt_devname, the string that the caller gave, unless the driver has a show_devname method: nfs, cifs, btrfs, and afs do. The kernel does not check this string for a filesystem without a block device, so tmpfs can claim to come from /dev/sda1. The last two fields are the dump frequency and the fsck order of fstab. The kernel does not know them and always prints 0 0; they keep getmntent() and old tools working. The field ro or rw combines the mount and the superblock, through __mnt_is_readonly(): this file cannot tell which of the two is read-only.
:::

## The options field merges five lists

| Order | Source | Printed by | Examples |
|---|---|---|---|
| 1 | Mount or superblock | `__mnt_is_readonly()` | `ro`, `rw` |
| 2 | Superblock flags | `show_sb_opts()` | `sync`, `dirsync`, `mand`, `lazytime` |
| 3 | Security module | `security_sb_show_options()` | `seclabel`, `context=` |
| 4 | Mount flags | `show_vfsmnt_opts()` | `nosuid`, `nodev`, `noexec`, `noatime`, `relatime`, `idmapped` |
| 5 | Filesystem driver | `show_options()` of the driver | `data=ordered`, `lowerdir=`, `size=` |

- Drivers often print only what differs from the default: a missing option is not a disabled option
- Options of user space, such as `nofail` or `x-systemd.*`, are not here: see `/run/mount/utab` and `/etc/fstab`

::: notes
So the statement "the options are the ones I passed" is wrong in both directions. Some options that you passed disappear, and some that you did not pass, such as relatime or the block size computed by the driver, appear. ext4 shows the complete list, with defaults, in /proc/fs/ext4/DEVICE/options. strictatime is never printed: it is the absence of relatime and noatime. The mountinfo file separates the sources: group 4 goes in field 6, with ro or rw for the mount alone, and groups 2, 3, and 5 go in the last field, with ro or rw for the superblock alone. Remounting a filesystem by copying this field back to mount(8) is unsafe for the same reasons.
:::

## Names are escaped: split first, unescape second

| Character | Written as | Where |
|---|---|---|
| Space | `\040` | Every name |
| Tab | `\011` | Every name |
| Newline | `\012` | Every name |
| Backslash | `\134` | Every name |
| `#` | `\043` | Source and type only |

Real lines from the lab VM, fields 5 and following:

```text
/mnt/hard/two\040words rw,relatime shared:1 - tmpfs src\040two\040words rw
/mnt/hard/back\134slash rw,relatime - tmpfs src\040back\134slash rw
/mnt/hard/has#hash rw,relatime - tmpfs src\040has\043hash rw
/mnt/hard/empty rw,relatime - tmpfs  rw
```

The type can have a suffix: `fuse.sshfs` is type `fuse`, subtype `sshfs`. Only fuse and fuseblk accept one.

::: notes
mangle() escapes the source and the type, with # added so that the line is not taken for a comment by getmntent(). seq_path_root() escapes the mount point with the four other characters only. A source can be the empty string: then two spaces follow each other, as in the last line shown, and a parser that merges spaces shifts every following field. The kernel stores the string as given: it can contain any byte except NUL, including control characters such as an escape sequence for the terminal. Do not print it raw. The subtype comes from the part after the dot in the type argument, or from the subtype= option of the new API, and lands in sb->s_subtype.
:::

## mountinfo adds identity, structure, and propagation

![D12-2. A line of /proc/self/mountinfo from the lab VM, annotated](../diagrams/svg/D12-2-mountinfo-line.svg)

::: notes
The line shows a bind mount of a subdirectory. Fields 1 and 2 build the tree: the parent of the first line may be missing from the file, because it is outside the root of the process. Field 3 is s_dev: two lines with the same value share one superblock. Do not compare it with st_dev on btrfs, where each subvolume has its own. Field 4 is the root of the mount inside the filesystem: it differs from / for a bind mount, a btrfs subvolume, or a cgroup namespace. If that directory was removed, "//deleted" follows its name. New optional fields may come before the dash. propagate_from appears only if the master is not visible under the current root.
:::

## Each read() restarts the walk by mount ID

![D12-3. Reading /proc/self/mounts through seq_file](../diagrams/mermaid/D12-3-mounts-seq-file.mmd)

::: notes
seq_read_iter() fills a buffer of one page and returns it, even if the caller asked for more: the VM shows reads of a little less than 4096 bytes. A record that does not fit is produced again by the next call. Between two calls, namespace_sem is free and mounts can change. The position is the unique ID of the next mount, so a mount that exists during the whole read appears exactly once. The complete file is still not a snapshot of one instant. Since 6.8, the order is the order of the unique IDs, that is, of creation, not of the tree. A child can come before its parent after a move.
:::

## mountstats shows what a driver measures

```text
device 127.0.0.1:/ mounted on /mnt/nfs with fstype nfs4 statvers=1.1
	age:	90
	bytes:	8388608 8388608 0 0 8388608 8388608 2048 2048
	per-op statistics
	       WRITE: 32 32 0 8394368 3584 1476 2390 3878 0
	        OPEN: 14 14 0 3824 1956 12 143 156 12
	   READ_PLUS: 32 32 0 5632 8392448 36 236 311 0
```

- Every mount has a `device … mounted on … with fstype …` line; the rest depends on `show_stats()`: nfs, cifs, xfs, and btrfs have it
- NFS per-operation columns: requests, transmissions, timeouts, bytes sent, bytes received, then **queue, round trip, and total time** in milliseconds, then errors

::: embedded
Total time minus round trip and queue time is spent in the client. A large round trip points to the network or the server.
:::

::: notes
Extract from the lab VM: an NFS 4.2 loopback mount, 8 MiB written, then read; other lines are removed. The 32 writes waited 1476 ms in the queue and 2390 ms for the server, in total. The columns are printed by _print_rpc_iostats() in net/sunrpc/stats.c. The values are totals since the mount: take two readings and subtract, or use nfsiostat and mountstats from nfs-utils, which do that. Transmissions above requests mean retransmissions. The file has mode 0400 because it shows the activity of a mount to its owner only, while mounts and mountinfo are public. It exists per process, not per thread.
:::

## Two ways to wait for a change

| | `poll()` on mounts or mountinfo | fanotify, 6.15 and later |
|---|---|---|
| Setup | Open, read to the end, `poll(POLLPRI)` | `FAN_REPORT_MNT`, mark on a namespace file |
| Tells you | Something changed (`POLLERR` and `POLLPRI`) | Attach, detach, or both for a move, with a unique ID |
| Attribute change | Yes | No |
| Privilege | None | `CAP_SYS_ADMIN` in the owning user namespace |

```text
poll: changed (POLLPRI POLLERR): 27 mounts
poll: changed (POLLPRI POLLERR): 26 mounts
fanotify: attach mount 2147483701 tmpfs on /mnt/w
fanotify: detach mount 2147483701
```

::: notes
The output is from mntwatch in src/09-mount-api, in the lab VM. mounts_poll() compares ns->event with the value kept in the open file and always reports POLLIN, so waiting for POLLIN returns immediately and burns a processor. Wait for POLLPRI. Several changes between two calls give one wake-up. touch_mnt_namespace() runs for a mount, an unmount, a propagation change, and an attribute change; a superblock reconfiguration with fspick() does not call it, so an option change can go unnoticed by both interfaces. With fanotify, the queue can overflow, which gives FAN_Q_OVERFLOW: list everything again. A detached mount can no longer be described, so keep your own table by unique ID.
:::

## A text table has limits that no parser can fix

- **Cost:** a change of one mount makes every watcher read everything. With 2000 mounts in the VM: 30 `read()` calls and 113 kB each time
- **Order:** the last line for a path is not always the visible mount. `MOVE_MOUNT_BENEATH` adds a line for a mount that is under the older one: follow the parent IDs
- **IDs:** field 1 is reused after an unmount
- **Races:** a mount can disappear between the read and the next `open()` of its path
- **Hidden entries:** mounts outside the root, detached mounts, and lazily unmounted ones are absent

```text
38 39 0:32 / /mnt/c rw,relatime - tmpfs v1 rw
39 33 0:33 / /mnt/c rw,relatime - tmpfs v2 rw
```

::: notes
The lines come from the lab VM: the mount with the higher ID is beneath the older one, because the parent of the older line is the new mount. findmnt and most scripts take the last line. systemd and container runtimes hit the cost problem first: each new container causes a storm of full reads in every process that watches the file. To identify the mount of an open file safely, use statx() with STATX_MNT_ID_UNIQUE on the descriptor, or the mnt_id line of /proc/self/fdinfo/N for the old ID, and never a comparison of path prefixes.
:::

## listmount() and statmount() return structured data

<!-- include: src/09-mount-api/lsmnt.c:33-47 lang=c -->

```text
2147483674  2147483650  9p "root0" "/"
2147483675  2147483674  devtmpfs "devtmpfs" "/dev"
2147483676  2147483674  proc "proc" "/proc"
```

- Both date from Linux 6.8. No C library wrapper in glibc 2.41: call `syscall(2)`
- The IDs are unique until reboot and start above 2^31, so they cannot be confused with old IDs

::: notes
Output from the lab VM. listmount() returns up to one million IDs in creation order; pass the last one in param to continue. LSMT_ROOT means the root of the caller, and another ID lists the mounts below it. statmount() works like statx(): request a mask, then test the returned mask, because an older kernel ignores what it does not know. Strings are not escaped, except in mnt_opts; opt_array gives the same options unescaped, one by one. It costs one call per mount: in the VM, the full list of 2027 mounts took 2060 calls, against 30 reads of mountinfo. The gain is for one mount. Additions: options in 6.11, source and subtype in 6.13, ID mappings in 6.15, STATMOUNT_BY_FD in 7.0.
:::

## Choose the interface by the question

| Need | Use |
|---|---|
| A human looks at the mounts | `findmnt`, `findmnt -o +PROPAGATION` |
| A shell script tests one path | `findmnt -n -o FSTYPE --target PATH`, `mountpoint -q PATH` |
| A program for old and new kernels | libmount, or a correct `mountinfo` parser |
| A program with thousands of mounts | `listmount()`, `statmount()`, fanotify |
| The mount of an open file | `statx(STATX_MNT_ID_UNIQUE)`, then `statmount()` |
| Another namespace | `/proc/PID/mountinfo`, or `lsmnt -N /proc/PID/ns/mnt` |
| Legacy code with `getmntent()` | `/proc/self/mounts` |

- `/etc/mtab` must be a link to `/proc/self/mounts`. A regular file there is wrong as soon as a namespace exists
- `/run/mount/utab` keeps the options that only user space knows; libmount merges both

::: notes
In the lab VM, findmnt of util-linux 2.41.5 still reads /proc/self/mountinfo. libmount merges it with utab, unescapes the names, and hides the difference between kernels; use it from C, Python, or the findmnt command with --json. The -T option of findmnt climbs from a file to its mount; it compares paths, so statx() is safer in a program. The nsfs files give one more tool: the NS_MNT_GET_NEXT ioctl walks through all mount namespaces of the system for a privileged process, which answers "who still has this disk mounted" without scanning /proc.
:::

## Lab 12: write a parser and prove it

**Time:** 30 minutes. **Files:** `labs/lab12/`

1. Create mounts with spaces, tabs, newlines, backslashes, `#`, and an empty source
2. See how the usual `awk` one-liner fails
3. Complete `unescape()` and `parse_line()` in `start/mntparse.c`
4. Compare with `lsmnt -q`, which uses `statmount()`

```text
ok: 26 mounts, same fields in both outputs
ok: mountinfo rebuilt from statmount(), line by line
```

**Success:** `diff` prints nothing.

::: notes
The output comes from check.sh in the lab VM. The check also rebuilds complete mountinfo lines from statmount() with lsmnt -i and compares them with the kernel text, so the two interfaces agree on every field. The usual mistakes: strtok(), which merges the spaces around an empty source; unescape before split, which creates new delimiters; a fixed number of optional fields. Fast groups can add the unique ID to their program with statx(), or list the mounts of a second namespace with setns() and compare with lsmnt -N.
:::

## Key takeaways

- `/proc/mounts` shows the namespace and the root of one process, never "the system"
- Parse `mountinfo`, not `mounts`: it separates mount and superblock options, and has IDs
- Split at spaces, find the lone `-`, then unescape; accept an empty source
- The options shown are neither the options passed nor all the options in force
- `poll()` says that something changed; fanotify says which mount
- `statmount()` gives unique IDs and typed fields, for one mount at a time

::: notes
Return to the scripts that participants use on their products. Typical findings: grep on /proc/mounts for a path, which matches a prefix of another path; a test for "rw" that matches the word in another option; a health check that runs in the namespace of the monitoring service and not in that of the application. For each one, name the replacement from the comparison table. A tool that must support a 6.1 LTS kernel needs the text files; plan the binary interface as an optimization with a fallback on ENOSYS.
:::

## Quiz

1. Two processes read `/proc/mounts` and get different lines. Give two reasons.
2. The line in `mounts` says `ro`. Is the filesystem read-only?
3. Which field tells you that two lines share one superblock?
4. Why does `poll(POLLIN)` on `mountinfo` use 100% of a processor?
5. Your program stores mount IDs from field 1. What can go wrong, and what is the fix?

::: notes
Answers. 1: They are in different mount namespaces, or they have different root directories after chroot() or pivot_root(). 2: Not necessarily. The mount or the superblock is read-only; mountinfo shows each one: field 6 for the mount, the last field for the superblock. 3: Field 3 of mountinfo, major:minor. 4: The file is always readable, so POLLIN is always set. Wait for POLLPRI, then read from offset 0. 5: The kernel reuses the ID after an unmount, so an entry can describe another mount. Use the 64-bit unique ID from statx() or statmount().
:::
