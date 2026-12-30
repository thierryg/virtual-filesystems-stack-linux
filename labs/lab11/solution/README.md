# Lab 11 — Solution

`block-filesystems.conf` goes to `/etc/modprobe.d/`. `fs-audit.sh` prints the state of each filesystem type: registered, loadable, or blocked.

**Step 3.** The new line is the last one. `register_filesystem()` adds each type at the tail of the list with `hlist_add_tail_rcu()`, so the file is in registration order.

## Answers

1. `fsopen()` checks `may_mount()`, which asks for `CAP_SYS_ADMIN` in the user namespace that owns the mount namespace. The user has it in their own user namespace. Then `get_fs_type()` calls `request_module()`, and `modprobe` runs as root. The error comes later: `mount_capable()` refuses a type without `FS_USERNS_MOUNT` when `fsconfig(CMD_CREATE)` runs.
2. `blacklist` makes modprobe ignore the aliases of the module, so the automatic request for `fs-xfs` finds nothing. `modprobe xfs` still works. `install` replaces the action for the alias and for the name. Neither stops root from running `insmod` on the file.
3. Remove the driver from the kernel configuration; disable module loading after boot with `kernel.modules_disabled=1`. Module signatures and a restriction of unprivileged user namespaces also reduce the exposure.
4. libblkid reads the magic number on the device and finds `xfs`. `mount(8)` then passes that type to the kernel, which loads the module.
