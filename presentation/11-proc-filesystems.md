---
module: 11
title: /proc/filesystems
part: III
minutes: 30
slides: 8
labs: lab11
kernel: 7.4
---

## /proc/filesystems lists what is registered now

![D11-2. /proc/filesystems of the lab VM, annotated](../diagrams/svg/D11-2-proc-filesystems.svg)

::: notes
The content comes from the lab VM, before and after mounts loaded modules. Each line is an optional "nodev", one tab, and the name. The tab is always there, so a line without nodev starts with a tab: a shell read, or awk with $NF, handles both forms. The order is the registration order, which follows the initcall levels and the link order for built-in types, then the load order for modules. The file says nothing about what is mounted, and nothing about a type that a module could add. There is one list per kernel: namespaces do not filter it. The goal of this module is to read the file correctly, and to know what it does not say.
:::

## Registration appends to a list; reading copies a cached string

```c
/* fs/filesystems.c, filesystems_proc_show() */
for (;;) {
	scoped_guard(rcu) {
		fss = rcu_dereference(file_systems_string);
		if (likely(fss)) {
			seq_write(m, fss->string, fss->len);
			return 0;
		}
	}
	int err = regen_filesystems_string();
	if (unlikely(err))
		return filesystems_proc_show_fallback(m, v);
}
```

- `register_filesystem()`: checks the parameter table, refuses a duplicate name with `EBUSY`, adds the type at the tail, drops the cached string
- `unregister_filesystem()`: removes the type, drops the string, waits for an RCU grace period

::: older
Up to 7.1, a reader-writer lock protected the list and each read walked it. RCU and the cached string appeared in 7.2.
:::

::: notes
The string exists because many ordinary programs read this file at startup, through libselinux; a comment in the source names sed. regen_filesystems_string() computes the size under file_systems_lock, allocates without the lock, takes it again, and starts over if the generation counter file_systems_gen changed. If the allocation fails, the fallback walks the list directly, so the read never fails for lack of memory. The file is created with proc_create_single() and marked permanent, which removes the reference counting of removable proc entries. The name must not contain a dot: BUG_ON(strchr(fs->name, '.')) protects the type.subtype syntax. The release was found by comparing fs/filesystems.c of 6.12, 6.19, and 7.0 to 7.4.
:::

## nodev means "needs no block device", not "virtual"

`nodev` is printed when `FS_REQUIRES_DEV` is absent from `fs_flags`.

| Line | Data lives | Block device |
|---|---|---|
| `ext4`, `xfs`, `vfat` | On a disk | Yes |
| `fuseblk` | On a disk, read by a user process (ntfs-3g) | Yes |
| `nodev nfs4`, `nodev cifs`, `nodev 9p` | On a server | No |
| `nodev fuse` | Wherever the daemon wants | No |
| `nodev ubifs`, `nodev jffs2` | On raw flash (UBI or MTD) | No |
| `nodev overlay` | In other filesystems | No |
| `nodev proc`, `nodev sysfs`, `nodev fusectl` | Nowhere: generated on read | No |

::: warning
This `nodev` has nothing to do with the `nodev` mount option, which forbids device nodes.
:::

::: notes
FS_REQUIRES_DEV has few users. The NFS server is one: exporting a nodev filesystem needs an fsid= option or a UUID (check_export() in fs/nfsd/export.c). The root mount code is another: list_bdev_fs_names() gives mount_root_generic() in init/do_mounts.c the types to try when rootfstype= is absent. Programs use it the same way: mount(8) and other tools skip the nodev lines when they guess a type. The flag does not select the superblock helper; the driver does that in get_tree(). FUSE registers three types: fuse, fuseblk when CONFIG_BLOCK is set, and fusectl, the control filesystem of /sys/fs/fuse/connections. fuseblk is registered first in fuse_fs_init(). An sshfs mount has the type fuse.sshfs, but this file shows only fuse: the subtype belongs to a mount, not to a registered type.
:::

## A missing type can still be mounted: the kernel loads it

![D11-1. Mounting xfs when its module is not loaded](../diagrams/mermaid/D11-1-autoload.mmd)

::: notes
get_fs_type() in fs/filesystems.c looks up the name, calls request_module("fs-%.*s") if it is absent, and looks again. The alias comes from MODULE_ALIAS_FS("xfs") in the driver, and depmod stores it in modules.alias. Without the prefix, any user could load any module by naming it as a filesystem type; the prefix limits the request to filesystems. The lookup stops at the first dot, so fuse.sshfs asks for fs-fuse, and a dot is accepted only for a type with FS_HAS_SUBTYPE: fuse and fuseblk. If modprobe succeeds without registering the type, the kernel logs "request_module fs-... succeeded, but still no fs?" once. The user-visible error is ENODEV, printed by mount(8) as "unknown filesystem type".
:::

## Any user namespace can trigger the load

- `fsopen()` and `mount(2)` check `CAP_SYS_ADMIN` in the user namespace that owns the mount namespace, **then** load the module
- `mount_capable()` refuses the mount later; the module stays loaded

Real output, as user 65534 in the lab VM:

```text
fsopen() = 3
fsconfig(SET_STRING, "source", "none") = 0
fsconfig(CMD_CREATE) = -1 Operation not permitted
$ tail -1 /proc/filesystems
	btrfs
```

::: security
Remove unused drivers from the configuration. If you cannot, use `install NAME /bin/false` in `/etc/modprobe.d`, or `kernel.modules_disabled=1` after boot. `blacklist` stops only the automatic load.
:::

::: notes
The point is the attack surface: a filesystem driver that nobody uses is reachable for every local user when unprivileged user namespaces are enabled. The mount itself fails for a type without FS_USERNS_MOUNT, but module init code has run, and a later vulnerability in a registered type is one step closer. An LSM can refuse the request: security_kernel_module_request() is called in __request_module(), and SELinux and IMA implement it. Other reachable routes are the automatic mount of removable media by a desktop, and udev. For a product, compare the output of the audit script of lab 11 with the list of filesystems that the product really mounts.
:::

## Who reads this file, and what to read instead

| Reader | Purpose |
|---|---|
| `mount(8)` without `-t` | libblkid first; if it finds nothing, `/etc/filesystems`, then this file |
| libselinux | Is `selinuxfs` registered? |

| Question | Source |
|---|---|
| What could a mount load? | `modules.alias`: `alias fs-NAME module` |
| What is built in? | `modules.builtin` in `/lib/modules/$(uname -r)/` |
| What was configured? | `zcat /proc/config.gz`, with `CONFIG_IKCONFIG_PROC` |
| What is mounted? | `/proc/self/mountinfo` (module 12) |

::: warning
A test such as `grep xfs /proc/filesystems` fails on a system that can mount xfs. Ask `modprobe -n -v fs-xfs` too.
:::

::: notes
strace -k in the lab VM shows both readers, with util-linux 2.41.5: libselinux opens the file each time a program linked with it starts, such as mount or findmnt, and libmount opens it only when libblkid finds no signature, then tries the types in order. The System V system call sysfs(2) gives the same list by index or by name; it exists only with CONFIG_SYSFS_SYSCALL, and no new program should use it. A driver can also be present and still refuse an image, because a feature such as a compression method is not compiled in. Only a test mount of a sample image, with the product kernel, can tell.
:::

## Lab 11, and key takeaways

**Lab, 15 minutes, `labs/lab11/`:** watch xfs appear when you mount it, load btrfs as an ordinary user, then block both. Success: the file does not change any more.

- The file lists registered types, in registration order, for the whole kernel
- `nodev` means that no block device is needed; network and flash filesystems have it
- A missing line does not mean "unsupported": check `modules.alias`
- A mount, or only `fsopen()`, loads a module, even for an unprivileged user with a user namespace
- Reading is cheap since 7.2: a copy of a cached string

::: notes
Run the lab before the summary. The lab kernel has ext4 built in, and xfs, btrfs, and f2fs as modules. Participants who work on a product should run solution/fs-audit.sh on their own image: modules.alias of one desktop distribution kernel, a 6.8, has 59 filesystem aliases. Ask which of them the product mounts. The next module covers the other half of the question: what is mounted, by whom, and with which options.
:::

## Quiz

1. `/proc/filesystems` has no `xfs` line. Can `mount -t xfs` work?
2. Why does `nfs4` have `nodev`, although its data is on disks?
3. Which mount types appear when the fuse module loads, and in which order?
4. An unprivileged user runs `fsopen("f2fs")` in a new user namespace. What remains afterwards?
5. A script counts the fields of each line to find the name. What is wrong?

::: notes
Answers. 1: Yes, if modules.alias has fs-xfs and modprobe is not configured to refuse it; get_fs_type() loads the module. 2: The client needs a server connection, not a block device; the flag describes the client side. 3: fusectl is separate; fuse_fs_init() registers fuseblk and then fuse, and the control filesystem comes after them. 4: The f2fs module, loaded and registered until somebody removes it. The mount fails with EPERM. 5: Lines without nodev have one word and start with a tab. Take the last field, as in awk '{ print $NF }'.
:::
