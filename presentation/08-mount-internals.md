---
module: 08
title: Mount internals
part: III
minutes: 90
slides: 20
labs: lab08
kernel: 7.4
---

## A mount is a kernel object of its own

| Term | Object | Answers |
|---|---|---|
| Filesystem type | `struct file_system_type` | Which code reads this format? |
| Superblock | `struct super_block` | Which instance: device, options, root? |
| Mount | `struct mount` | Where is it attached, with which restrictions? |
| Mount point | `struct mountpoint` | Which dentry is covered? |

One filesystem can be mounted many times, in many places, with different flags. By the end of this module, you can explain why an unmount succeeded and the disk is still busy.

::: notes
Everyday language merges these four terms, and most mount problems come from that. The definitions are in include/linux/fs.h (types, superblock) and fs/mount.h (struct mount, struct mountpoint, struct mnt_namespace). A filesystem driver only sees the public part of a mount, struct vfsmount in include/linux/mount.h: root dentry, superblock, flags, and ID mapping. real_mount() uses container_of() to go from the public to the private part. struct mountpoint exists only while something is mounted on the dentry or pins it; the dentry then carries DCACHE_MOUNTED, which tells the path walk to look in the mount hash.
:::

## One superblock can have many mounts

![D08-1. Two mounts, in two namespaces, that share one superblock](../diagrams/svg/D08-1-mount-objects.svg)

::: notes
setup_mnt() in fs/namespace.c takes one s_active reference per mount and adds the mount to sb->s_mounts, a list that a read-only remount walks to find writers. A namespace keeps its mounts in a red-black tree sorted by unique ID: this tree gives the order of /proc/self/mountinfo and the lookups of statmount(). The parent and child links form the visible hierarchy. A bind mount is not a special object: clone_mnt() copies a struct mount and may give it another root dentry of the same superblock. Nothing records which mount came first, so unmounting the "original" leaves the bind mount untouched.
:::

## The path walk crosses a mount with one hash lookup

From `fs/namespace.c`, `__lookup_mnt()`:

```c
/* fs/namespace.c */
struct mount *__lookup_mnt(struct vfsmount *mnt, struct dentry *dentry)
{
	struct hlist_head *head = m_hash(mnt, dentry);
	/* ... */
	hlist_for_each_entry_rcu(p, head, mnt_hash)
		if (&p->mnt_parent->mnt == mnt && p->mnt_mountpoint == dentry)
			return p;
	/* ... covers left by an unmounted parent ... */
	return NULL;
}
```

- Key: the pair (parent mount, dentry). The same dentry can be covered in one namespace and free in another
- `mount_lock` is a seqlock: a lookup never blocks, it retries
- `namespace_sem` serializes every change of the tree

::: notes
__traverse_mounts() in fs/namei.c loops: several mounts can be stacked on one directory, and the walk goes to the top. DCACHE_MOUNTED is only a hint, because the dentry may be a mount point in another namespace; the hash decides. The elided part is recent: a lazily unmounted tree keeps "covers", so that a process still inside it does not suddenly see the files that a child mount was hiding. The lookup returns a permanently empty nullfs mount instead. Covers appeared in 7.3 and are not in 7.2. The hash size can be set at boot with mhash_entries=, which matters only with tens of thousands of mounts.
:::

## mount(2) is six operations behind one call

`path_mount()` tests the flags in this order; the first match wins.

| Flags | Function | Effect |
|---|---|---|
| `MS_REMOUNT` and `MS_BIND` | `do_reconfigure_mnt()` | Change this mount only |
| `MS_REMOUNT` | `do_remount()` | Change the superblock, and this mount |
| `MS_BIND` | `do_loopback()` | Clone a mount |
| `MS_SHARED`, `MS_SLAVE`, … | `do_change_type()` | Change propagation |
| `MS_MOVE` | `do_move_mount_old()` | Move a mount |
| none of them | `do_new_mount()` | New mount, new or shared superblock |

::: warning
`mount --bind -o ro` needs two calls: the kernel ignores the other flags of an `MS_BIND` call. A tool that makes only the first one leaves the mount writable.
:::

::: notes
MS_REC extends a bind or a propagation change to the whole tree. path_mount() first removes the magic number 0xC0ED of old kernels, then splits the flags. MS_NOSUID, MS_NODEV, MS_NOEXEC, the atime flags, and MS_NOSYMFOLLOW become MNT_ flags of the mount. MS_SYNCHRONOUS, MS_DIRSYNC, MS_LAZYTIME, and others become SB_ flags of the superblock. MS_RDONLY becomes both. relatime is the default unless noatime is given. The option string is limited to one page, and everything fails with a single errno: these two limits motivated the new API.
:::

## The legacy path does everything in one call

![D08-2. mount(2) from the system call to the mount tree](../diagrams/mermaid/D08-2-mount-syscall.mmd)

::: notes
Since Linux 7.0, file_system_type has no mount method: both APIs go through struct fs_context. do_new_mount() sets fc->oldapi, so that a driver can keep a historical behavior for mount(2) only. The context has no message log here, so logfc() sends driver messages to printk: with mount(2), the explanation is in dmesg. LOCK_MOUNT() takes the inode lock of the mount point and namespace_sem, then checks that nobody mounted something there in the meantime. do_add_mount() refuses with EBUSY the same filesystem twice in a row on one mount point.
:::

## The file-descriptor API splits the work

| System call | Object | Role |
|---|---|---|
| `fsopen()` | context | Pick a filesystem type |
| `fspick()` | context | Pick the superblock of a mounted path, to change it |
| `fsconfig()` | context | Set one parameter, create, or reconfigure |
| `fsmount()` | mount | Create a detached mount, with its attributes |
| `open_tree()` | mount | Open a path, or clone a tree (`OPEN_TREE_CLONE`) |
| `move_mount()` | mount tree | Attach, move, or mount beneath |
| `mount_setattr()` | mounts | Change attributes, propagation, or ID mapping, also recursively |

`fsopen()` and its family date from Linux 5.2, `mount_setattr()` from 5.12, and `open_tree_attr()`, which clones and sets attributes in one step, from 6.15.

::: notes
Each object is a file descriptor, so a privileged helper can prepare a mount and send it to another process over a UNIX socket. The first group works on the superblock, the second on mounts. mount_setattr() is the only call that applies a flag to a whole tree atomically: mount_setattr_prepare() checks every mount, then mount_setattr_commit() cannot fail. With mount(2), a read-only recursive bind needs one call per mount and leaves a window. glibc has wrappers since 2.36. util-linux uses this API when the kernel has it. The release numbers were checked in the system call tables of the releases.
:::

## Each step can fail, and can say why

![D08-3. The file-descriptor mount API, with one refused option](../diagrams/mermaid/D08-3-fd-mount-api.mmd)

::: notes
The context has a phase, enum fs_context_phase in include/linux/fs_context.h: parameters, creating, awaiting mount, and so on. A call in the wrong phase gets EBUSY. After a refused parameter the context is still usable. After a failed CMD_CREATE it is in FS_CONTEXT_FAILED and only good for reading the log. fsmount() creates the mount in an anonymous mount namespace; if the descriptor is closed before move_mount(), dissolve_on_fput() unmounts it. After fsmount(), vfs_clean_context() turns the same context into a reconfiguration context. String values are limited to 255 characters: strndup_user(_value, 256). overlayfs therefore accepts lowerdir+ several times.
:::

## Reading the messages takes one read() per message

<!-- include: src/09-mount-api/newmount.c:30-40 lang=c -->

Real output, one refused option and one refused reuse:

```text
fsconfig(SET_STRING, "colour", "red") = -1 Invalid argument
  kernel: e ext4: Unknown parameter 'colour'
fsconfig(CMD_CREATE_EXCL) = -1 Device or resource busy
  kernel: w ext4: reusing existing filesystem not allowed
```

::: notes
The output comes from the lab VM, kernel 7.4. fscontext_read() in fs/fsopen.c returns one message per call, with a level letter: e for error, w for warning, i for information. The queue keeps eight messages, and logfc() drops the oldest one when it is full. A buffer that is too small gives EMSGSIZE and keeps the message. An empty queue gives ENODATA. The driver side is invalf(), errorf(), warnf(), and infof() in include/linux/fs_context.h. A driver that still uses printk leaves the queue empty, so a good tool prints the errno as well and mentions dmesg. ext4 prints most of its superblock errors with ext4_msg(), that is, in the kernel log.
:::

## Superblock options and mount attributes are different settings

| | Superblock option | Mount attribute |
|---|---|---|
| Examples | `data=`, `commit=`, `sync`, `lazytime` | `nosuid`, `nodev`, `noexec`, `noatime` |
| Scope | Every mount of the instance | One mount |
| New API | `fsconfig()` | `fsmount()`, `mount_setattr()` |
| `ro` | The filesystem stops writing | Writes through this mount fail |

The same ext4 disk, mounted twice, in the lab VM:

```text
38 33 253:0 / /mnt/a rw,relatime - ext4 /dev/vda rw
39 33 253:0 / /mnt/b ro,nosuid,relatime - ext4 /dev/vda rw
```

::: notes
__mnt_is_readonly() returns true if either the mount or the superblock is read-only, and mnt_want_write() uses it before each modification. A read-only mount does not stop the filesystem itself: ext4 replays its journal and updates its superblock on a mount that is ro only at the mount level. For a forensic copy or a damaged disk, make the block device read-only. mount -o remount,ro without bind changes the superblock, and fails with EBUSY if any mount has a file open for writing: sb_prepare_remount_readonly() walks sb->s_mounts. With the new API, "ro" sent through fsconfig() sets SB_RDONLY, and MOUNT_ATTR_RDONLY sets the mount flag.
:::

## A second mount usually reuses the superblock

- `sget_fc()` walks the superblocks of the type and calls a test function of the driver
- Block filesystems: `sget_dev()` compares the device number. The new options are **ignored**
- tmpfs: `get_tree_nodev()` always creates a new superblock
- NFS compares the server, the export, and the options, so it can share or not

`FSCONFIG_CMD_CREATE_EXCL` (6.6 and later headers) returns `EBUSY` instead of reusing a superblock.

::: warning
`mount -o data=journal /dev/sda1 /b` succeeds and changes nothing if `/dev/sda1` is already mounted on `/a` with other options. Check `mountinfo`, not the exit status.
:::

::: notes
get_tree_bdev_flags() in fs/super.c handles the reuse for block devices: the only difference it refuses is read-only against read-write, with EBUSY and the message "Can't mount, would change RO state". Reuse is necessary: two superblocks on one disk would have two caches and would corrupt it. sget_fc() also refuses to share a superblock across user namespaces. fc->exclusive comes from the EXCL command, and the message "reusing existing filesystem not allowed" is in the context log. The exclusive mode is the right choice for a service that must be sure that its own options, such as an overlayfs layer set or a quota option, are in force.
:::

## Bind, move, and beneath change the tree only

- **Bind:** `do_loopback()` clones one mount, or a tree with `MS_REC`. No superblock is created
- **Move:** `do_move_mount()` refuses a source below a shared parent, and a locked source
- **Beneath:** `MOVE_MOUNT_BENEATH` inserts a mount under the top one. Unmount the top, and the new one appears, without a moment where the directory is empty

```text
38 39 0:32 / /mnt/c rw,relatime - tmpfs v1 rw    # parent 39: on top, visible
39 33 0:33 / /mnt/c rw,relatime - tmpfs v2 rw    # beneath, visible after umount
```

::: embedded
Mount beneath swaps an application partition after an update: processes that hold files on the old version keep it, new lookups see the new one.
:::

::: notes
The two mountinfo lines come from the lab VM, with comments added; newmount -b passes MOVE_MOUNT_BENEATH. A non-recursive bind of a tree that has locked children is refused: it would reveal what they hide. can_move_mount_beneath() refuses cases that make no sense with propagation, for example when the parent would propagate a copy on top of the mount itself. In 7.4, it also refuses to put a mount namespace file beneath a locked mount. The mount(8) of the lab image, util-linux 2.41.5, has no option for it. A move is an atomic operation under namespace_sem and mount_lock, and the mount keeps both of its IDs.
:::

## Propagation copies mount events between namespaces

![D08-4. Propagation types between a host and a child mount namespace](../diagrams/svg/D08-4-propagation.svg)

::: notes
Propagation concerns mount and unmount events below a mount, not file data. Peers form a group with an ID, shown as shared:N in mountinfo. A slave shows master:N. A mount can be both, which gives a chain: it receives from its master and sends to its own peers. The kernel default is private; systemd makes / shared at boot, and unshare(1) makes everything private in the new namespace unless you pass --propagation unchanged. propagate_mnt() in fs/pnode.c creates one copy per receiver before anything becomes visible, so a failure leaves no partial state. A new mount below a shared parent becomes shared. Documentation/filesystems/sharedsubtree.rst has the full tables for bind and move.
:::

## A namespace owns a tree; pivot_root() swaps its root

- `unshare(CLONE_NEWNS)`: `copy_mnt_ns()` clones every mount. A new user namespace turns shared mounts into slaves
- `pivot_root()` exchanges the root mount; `chroot()` changes only the starting point of the path walk
- Since 7.0, an immutable, empty **nullfs** is the bottom mount, with ID 1; rootfs is on top of it. `pivot_root()` now works from an initramfs
- New calls create a namespace without a full copy:

| Call | From headers | Result |
|---|---|---|
| `open_tree(OPEN_TREE_NAMESPACE)` | 7.0 | New namespace that holds a clone of one tree |
| `fsmount(FSMOUNT_NAMESPACE)` | 7.1 | New namespace that holds the new mount |
| `clone3(CLONE_EMPTY_MNTNS)` | 7.1 | New namespace with the bottom mount only |

::: notes
A container runtime used to copy the host tree with unshare(), then remove it with pivot_root() and a lazy unmount. The three new calls skip the copy, which costs time and lock contention with thousands of mounts. All return an nsfs descriptor for setns(), except CLONE_EMPTY_MNTNS, which moves the new task there. init_mount_tree() in fs/namespace.c creates the nullfs and rootfs mounts and checks that their IDs are 1 and 2. In the lab VM, the parent of / is mount 1: the kernel used init_pivot_root() to replace rootfs. Before 7.0, rootfs was the bottom mount and pivot_root() failed with EINVAL there, which is why initramfs scripts use switch_root. OPEN_TREE_DROP_MNTNS_MOUNTS is new in 7.4.
:::

## An unprivileged mount needs the consent of the driver

| Flag of `file_system_type` | Meaning | Examples in 7.4 |
|---|---|---|
| `FS_USERNS_MOUNT` | Root of a user namespace can mount it | tmpfs, overlay, fuse, proc, sysfs, devpts, bpf |
| `FS_USERNS_MOUNT_RESTRICTED` | Only if a full instance is already visible | proc, sysfs |
| `FS_USERNS_DELEGATABLE` | A privileged process can mount it for a user namespace | nfs, nfs4 |
| `FS_ALLOW_IDMAP` | Supports ID-mapped mounts | ext4, xfs, btrfs, f2fs, erofs, overlay |

- `mount_capable()` checks `CAP_SYS_ADMIN`: globally by default, in the user namespace with the first flag
- An **ID-mapped mount** shifts the owners seen through one mount. The disk does not change

::: notes
Block filesystems have no FS_USERNS_MOUNT flag: a crafted image attacks the parser in the kernel. fuseblk does not have it either, but fuse does, because a user process does the parsing. The restricted and delegatable flags are in the headers from 7.2; before that, an SB_I_USERNS_VISIBLE superblock flag did the first job. mount_too_revealing() implements the restriction: a container whose /proc is partly covered cannot mount a fresh, uncovered one, unless it uses subset=pid. An ID mapping comes from a user namespace file, through mount_setattr() with MOUNT_ATTR_IDMAP, and can_idmap_mount() accepts it only on a mount that was never attached. This is how a container shares a host directory without a recursive chown.
:::

## umount2() has four behaviors

| Flags | Effect | Result if the mount is used |
|---|---|---|
| none | Unmount, and wait for the superblock shutdown | `EBUSY` |
| `MNT_DETACH` | Remove from the tree now, free later | Success; the disk stays in use |
| `MNT_FORCE` | First ask the driver to abort requests: `umount_begin()` | `EBUSY` is still possible |
| `MNT_EXPIRE` | First call marks, second call unmounts if unused | `EAGAIN`, then `EBUSY` |

Who holds it? Open files, current directories, memory mappings, loop devices, swap files, child mounts, **and copies in other namespaces**.

```sh
fuser -vm /mnt/data                          # processes of this PID namespace
grep -l ' /dev/vda ' /proc/[0-9]*/mountinfo  # mounts in any namespace
```

::: notes
propagate_mount_busy() counts references: two are expected, one of the tree and one of the path of the system call. The caller also gets EBUSY for a child mount. umount_begin() exists for network filesystems and FUSE: 9p, nfs, cifs, ceph, and fuse implement it; ext4 does not, so MNT_FORCE changes nothing there. After a lazy unmount the device can still be written, and a new mount of the same device reuses the live superblock. Removing a USB key then loses data. A copy of the mount in another namespace does not make umount fail: the unmount succeeds, and the superblock survives. That explains a disk that mkfs or cryptsetup reports as busy when nothing is mounted in the current namespace.
:::

## A mount outlives its place in the tree

![D08-5. Life cycle of a mount](../diagrams/svg/D08-5-mount-life.svg)

::: notes
Two reference counts matter. The mount count is per CPU (struct mnt_pcp), so that open() and close() on different processors do not share a cache line; mntput() can only see zero after mnt_ns is NULL, that is, after the unmount. The superblock count, s_active, falls with each freed mount. umount_tree() marks the mounts and removes them from the namespace, and namespace_unlock() drops the references after an RCU grace period. cleanup_mnt() runs as task work: for a normal umount2(), the superblock is written and the device closed before the system call returns to user space. After MNT_DETACH, this happens in the context of whoever drops the last reference, at an unpredictable time.
:::

## Mount security relies on flags that others cannot clear

- `nosuid`: set-user-ID bits and file capabilities are ignored (`mnt_may_suid()`)
- `nodev`: device nodes cannot be opened (`may_open_dev()`)
- `noexec`: no `execve()`, no executable mapping (`path_noexec()`)
- `nosymfollow`: symbolic links are not followed; `readlink()` still works
- **Locked mounts:** in a new user namespace, `lock_mnt_tree()` freezes the flags, and `MNT_LOCKED` forbids unmounting one mount to see what it hides
- **LSM hooks:** `sb_mount`, `sb_umount`, `sb_pivotroot`, `move_mount`, `sb_kern_mount`, `fs_context_parse_param`

::: security
Mount `/tmp`, `/data`, and removable media with `nosuid,nodev`, and `noexec` where possible. `noexec` does not stop `sh script` or an interpreter.
:::

::: notes
mnt_may_suid() also ignores set-user-ID bits on a mount that belongs to another mount namespace. The hook security_sb_mount() is called only by mount(2). A policy that filters only this hook misses the new API: fsopen() plus move_mount() reaches move_mount and sb_kern_mount. In 7.4, SELinux, AppArmor, and Landlock implement move_mount; Tomoyo implements sb_mount but not move_mount. Landlock denies all mount changes to a sandboxed process that has a filesystem rule. seccomp filters must also list both families, and cannot read the strings that the calls receive. With audit, 7.4 logs the filesystem name of fsopen() in an AUDIT_FSOPEN record.
:::

## Lab 08: mount by hand, then test propagation

**Time:** 35 minutes. **Files:** `labs/lab08/`

1. Mount ext4 with `newmount -v` and match each line with a system call
2. Provoke four failures and read the message of the driver
3. Create a read-only view of a writable filesystem
4. Complete `propagation.sh`, predict its three lines, and run it

```text
shared: host-to-child=yes child-to-host=yes
slave: host-to-child=yes child-to-host=no
private: host-to-child=no child-to-host=no
```

**Success:** your table matches the output, and you can say which descriptor held the mount before `move_mount()`.

::: notes
The output is from the solution script in the lab VM. Give the class five minutes to fill in the table before anybody runs the script; most people expect the slave line to be symmetric. If time is short, skip step 3. A frequent mistake in step 4 is to forget --propagation unchanged: unshare(1) then makes every line "no". Another is to look for the mount with findmnt in the host for the child: use nsenter, or read /proc/PID/mountinfo, which shows the namespace of that process.
:::

## Key takeaways

- A superblock is one instance of a filesystem; a mount attaches it to a place, with its own flags
- The file-descriptor API separates the superblock, the mount, and the attachment, and returns messages
- A second mount of a block device reuses the superblock and ignores the new options, unless you ask for `CMD_CREATE_EXCL`
- `ro` exists twice: check both parts of the `mountinfo` line
- Propagation decides who sees a mount; private is the kernel default, shared is the systemd default
- A successful unmount does not prove that the device is free

::: notes
Ask for one example of each point from the participants' own products. The point that causes most field problems is the last one: update scripts that unmount a partition, get success, and write an image to a device that a service still uses in its own mount namespace. systemd services with PrivateTmp=, ProtectSystem=, or PrivateMounts= have such a namespace. A robust script opens the block device with O_EXCL: it fails with EBUSY as long as any superblock uses the device. Module 09 applies these mechanisms to local filesystems, and module 12 shows how to inspect them.
:::

## Quiz

1. `/dev/sda1` is mounted on `/a`. What does `mount -o commit=60 /dev/sda1 /b` do with the option?
2. Which system call makes a mount visible in the new API?
3. A driver refuses an option. Where is the message with `mount(2)`, and where with `fsconfig()`?
4. A host mount is shared, and its copy in a container is a slave. The container mounts something below it. Who sees it?
5. `umount /data` succeeds, but `mkfs /dev/sda1` reports that the device is in use. Give two explanations.

::: notes
Answers. 1: Nothing. sget_dev() finds the existing superblock, and the option is parsed but never applied. 2: move_mount(). fsmount() creates the mount in an anonymous namespace. 3: In the kernel log for mount(2), because the context has no message queue; in the queue of the context for fsconfig(), one read() per message. Messages that a driver sends with printk go to the kernel log in both cases. 4: Only the container, and the slaves or peers of its own copy. A slave receives and does not send. 5: A copy of the mount exists in another mount namespace; or the unmount was lazy, and a process still has an open file.
:::
