---
module: 09
title: Mounting local filesystems
part: III
minutes: 75
slides: 18
labs: lab09
kernel: 7.4
---

## A local mount connects a driver, a source, and a state

| Question | Who answers | Typical failure |
|---|---|---|
| Where are the bytes? | Block device, UBI volume, file, or memory | `No such file or directory`, `not a block device` |
| Which driver reads them? | `-t`, or detection by libblkid | `unknown filesystem type` |
| Is the content consistent? | `fill_super()` and journal recovery | `wrong fs type, bad superblock` |
| Who may write? | `ro`, the device, the superblock | `write-protected`, `EROFS` |

By the end, you can mount every common local type, build a verified read-only root, and find the cause of a failed mount.

::: notes
Module 08 explained the mount as a kernel object: contexts, trees, propagation. This module looks at the other half, the superblock and what is below it. The option tables of each filesystem are in Appendix D; here we discuss only the options that change safety, performance, or flash wear. All command output in this module comes from the lab VM, Linux 7.4 debug kernel, unless the notes say otherwise.
:::

## mount(8) does most of the work before the kernel is called

- **Source:** `UUID=` and `LABEL=` become a device path, through libblkid and `/dev/disk/by-*`
- **Missing arguments:** `mount /data` reads the rest from `/etc/fstab`
- **Type:** without `-t`, libblkid reads the magic numbers of the device
- **Helpers:** `/sbin/mount.<type>` runs instead, when it exists (NFS, SMB, FUSE)
- **Loop:** a regular file gets a loop device
- **User options:** `_netdev`, `user`, `x-systemd.*` never reach the kernel; libmount keeps some in `/run/mount/utab`

::: warning
A label is not unique. After you clone an SD card, two devices carry the same UUID, and the winner depends on probe order. Use `PARTUUID=` and change it on each copy.
:::

::: notes
Use mount -i to skip the helper, and mount -v or LIBMOUNT_DEBUG=all to see each decision. libmount uses the fsopen() family when the kernel has it, and falls back to mount(2). Therefore strace shows fsconfig() calls, not one mount() call. The kernel command line understands PARTUUID= and PARTLABEL= but not UUID=, because early_lookup_bdev() in block/early-lookup.c reads partition tables only, never filesystem superblocks. BusyBox mount has a much smaller parser: check that your options exist there.
:::

## Mounting ext4: from a path to a root dentry

![D09-1. Mounting ext4 from a block device](../diagrams/mermaid/D09-1-mount-ext4.mmd)

::: notes
The function names come from fs/super.c and fs/ext4/super.c in 7.4. get_tree_bdev() is generic: ext4, XFS, F2FS, EROFS, and VFAT all pass their own fill_super() to it. sget_dev() is the point where a second mount of the same device finds the existing superblock and skips everything below. When the requested ro state differs from the existing one, get_tree_bdev_flags() returns EBUSY with the message "Can't mount, would change RO state". setup_bdev_super() opens the device with the superblock as the holder. This makes the open exclusive: mkfs and a second filesystem type both get EBUSY. It also refuses a device that is frozen, for example during an LVM snapshot.
:::

## A read-only mount can write: the journal comes first

```c
/* fs/ext4/super.c, ext4_load_journal() */
if (ext4_has_feature_journal_needs_recovery(sb)) {
	if (sb_rdonly(sb)) {
		/* ... */
		if (really_read_only) {
			/* ... "write access unavailable, cannot proceed" */
			err = -EROFS;
			goto err_out;
		}
		/* ... "write access will be enabled during recovery" */
		enable_write = true;
	}
}
```

- After a power cut, `mount -o ro` replays the journal and **writes to the device**
- A device that is really read-only makes the mount fail with `EROFS`
- `-o ro,noload` skips the replay: the content may be inconsistent; use it for forensics only

::: notes
really_read_only is bdev_read_only() of the data device or of the journal device. The test therefore asks the block layer, not the mount options. This matters for evidence images, for a dm-verity device, and for an eMMC partition in permanent write protection: format such an image without a journal, or use EROFS or SquashFS. ext4 loads the journal before it reads the root inode, because the newest version of the root inode may still be in the journal; the comment in __ext4_fill_super() says so. XFS has the same rule, with the option norecovery. In the lab VM, the copy of a mounted disk was refused on a read-only loop device. On a writable one, mount -o ro succeeded, and the SHA-256 of the image had changed after the unmount.
:::

## A loop device turns a file into a disk

```console
# losetup --direct-io=on -f --show /mnt/b/disk.img
/dev/loop0
# losetup -l -O NAME,BACK-FILE,DIO,LOG-SEC,RO
NAME       BACK-FILE       DIO LOG-SEC RO
/dev/loop0 /mnt/b/disk.img   1     512  0
# mount /dev/loop0 /mnt/c
```

- `LOOP_CONFIGURE` sets the file, offset, sector size, and flags in one ioctl (`loop_configure()`)
- Buffered mode caches data twice: once for the mount, once for the backing file
- Direct I/O mode avoids the second copy, and lets a flush reach the disk with less work
- EROFS can mount an image file directly, without a loop device

::: notes
In drivers/block/loop.c, loop_update_dio() silently clears LO_FLAGS_DIRECT_IO when the backing file cannot do direct I/O with the sector size of the loop device. Always verify the DIO column of losetup -l. mount -o loop sets LO_FLAGS_AUTOCLEAR, so the device disappears at unmount. For partitions in an image, use losetup -P. The file-backed EROFS mode depends on CONFIG_EROFS_FS_BACKED_BY_FILE, default y in 7.4: erofs_fc_get_tree() first tries a block device and, on ENOTBLK, opens the path as a file. In the lab, mount -t erofs image.erofs /mnt/c worked and losetup -a stayed empty; findmnt showed the file itself as the source.
:::

## Device mapper stacks virtual disks under the filesystem

| Target | Used by | What it adds | What the mount sees |
|---|---|---|---|
| `linear`, `striped` | LVM | Resizable volumes | A normal disk |
| `snapshot`, `thin` | LVM | Point-in-time copies | A disk that can become full |
| `crypt` | cryptsetup, LUKS | Confidentiality | A disk; key needed first |
| `verity` | veritysetup | Verified reads | A read-only disk; `EIO` on a mismatch |
| `integrity` | integritysetup | Detects bad sectors on writable data | A slower disk |

```console
# dmsetup table              (LVM volume "data" with a snapshot; columns cut)
vg-data:      0 1048576 snapshot-origin 252:1
vg-data-real: 0 1048576 linear 253:0 2048
vg-snap:      0 1048576 snapshot 252:1 252:2 P 8
vg-snap-cow:  0 131072 linear 253:0 1050624
```

::: notes
The order is important. Activate from the bottom up, unmount from the top down. Each layer changes the queue limits: the filesystem sees the stacked limits, so alignment and discard support can be lost in the middle. dm-crypt drops discards unless allow_discards is set, because discards reveal the free space. dm-verity gives confidentiality to nobody: it only detects changes. Encryption without integrity does not detect changes either; combine dm-crypt with dm-integrity for a writable partition that needs both. For a root on device mapper without an initramfs, see dm-mod.create= in Documentation/admin-guide/device-mapper/dm-init.rst.
:::

## Raw NAND needs an attach step before the mount

```console
# ubiattach -m 0
UBI device number 0, total 2048 LEBs (264241152 bytes, 252.0 MiB), ...
# ubimkvol /dev/ubi0 -N rootfs -s 64MiB
Volume ID 0, size 521 LEBs (67221504 bytes, 64.1 MiB), LEB size 129024 bytes ...
# mount -t ubifs ubi0:rootfs /mnt/a ; findmnt -n /mnt/a
/mnt/a ubi0:rootfs ubifs  rw,relatime,assert=read-only,ubi=0,vol=0
```

- **Attach:** UBI reads the headers of every erase block to build its map (`ubi_attach()`)
- **Mount:** UBIFS opens a *volume*, by name or number, never a block device
- Attach time grows with the flash size; a fastmap avoids the full scan

::: embedded
On the command line: `ubi.mtd=rootfs root=ubi0:rootfs rootfstype=ubifs rw`. No `rootwait` is needed: the kernel does not look for a block device.
:::

::: notes
ubifs_get_tree() in fs/ubifs/super.c calls open_ubi(), which accepts a device node, ubi0:name, ubi0_1, ubi:name, and ubi1. There is no lookup_bdev() and no get_tree_bdev(): the superblock is anonymous, so /proc/filesystems says nodev for ubifs. mount_ubifs() then reads the superblock and master nodes, and replays the journal with ubifs_replay_journal(). scan_all() in drivers/mtd/ubi/attach.c does the full scan; scan_fast() uses the fastmap. parse_root_device() in init/do_mounts.c returns Root_Generic for names that start with mtd or ubi. The output comes from nandsim, a NAND simulator in memory: do not read a performance number from it.
:::

## tmpfs and zram: two ways to mount memory

| | tmpfs | ext4 on zram |
|---|---|---|
| Layer | Filesystem, no block device | Compressed block device |
| Data lives in | Page cache, can be swapped | zsmalloc pool, compressed |
| Default limit | 50% of RAM, for data | The size that you configure |
| Double caching | No | Yes: page cache plus zram |
| Memory returned on delete | At once | Only with `discard` or `fstrim` |

```console
# mount -o remount,size=8m /mnt/a          (16 MiB in use)
mount: /mnt/a: fsconfig() failed: tmpfs: Too small a size for current use.
```

::: warning
tmpfs has no reserve for root. One log file on an unlimited `/tmp` can push a small system into OOM. Always set `size=` and `nr_inodes=`.
:::

::: notes
The defaults come from shmem_default_max_blocks() and shmem_default_max_inodes() in mm/shmem.c: half of the RAM pages. A limit is not a reservation. A remount can change size, but not below the current use. The huge= option selects large folios (never, always, within_size, advise), and needs CONFIG_TRANSPARENT_HUGEPAGE: the lab kernel refuses it. zram is most useful as a swap device; as a disk, it fits logs and scratch data that compress well: /usr/share/doc took 58.6 MB of data and 41.6 MB of memory with lzo-rle in the lab. tmpfs with swap on zram often gives the same result with one cache less. ramfs has no limit at all and cannot be swapped: do not use it on a product.
:::

## A verified read-only root still needs somewhere to write

![D09-3. Secure embedded root: EROFS, dm-verity, overlayfs](../diagrams/graphviz/D09-3-secure-root.dot)

`mount -t overlay -o lowerdir=/ro,upperdir=/rw/upper,workdir=/rw/work root /newroot`

::: security
The upper layer hides verified files. A file planted in `upperdir` is executed with no check. Use tmpfs for the upper layer, or limit the overlay to `/etc` and `/var` with `noexec,nosuid,nodev`.
:::

::: notes
ovl_fill_super() in fs/overlayfs/super.c checks that upperdir and workdir are in the same mount and in separate subtrees: ovl_get_workdir() returns EINVAL otherwise. A new file is prepared in workdir and renamed into upperdir, so it appears atomically. The first write to a lower file copies the whole file up: a one-byte change in a 200 MB database costs 200 MB of flash writes. The volatile option skips all sync calls on the upper filesystem; after a crash the next mount refuses the directory, by design. Do not change a lower layer while the overlay is mounted: the result is undefined.
:::

## At boot, either /init or the kernel mounts the root

![D09-2. Boot: initramfs to final root](../diagrams/mermaid/D09-2-boot-root.mmd)

::: notes
kernel_init_freeable() in init/main.c tests access to ramdisk_execute_command, which is /init by default. If the file is there, the kernel never looks at root=: only your script does. If not, prepare_namespace() in init/do_mounts.c runs. It ends with init_pivot_root(".", ".") and a lazy unmount of the old root. This is new: in 7.4, init_mount_tree() in fs/namespace.c puts the writable rootfs on top of an empty nullfs mount, so rootfs is no longer the root of the tree and can be pivoted away and unmounted. Documentation/filesystems/ramfs-rootfs-initramfs.rst recommends the same pair of calls to an initramfs. switch_root from util-linux uses the older method, which works on every kernel: delete the files, move the new root over /, then chroot.
:::

## The kernel parameters for the root filesystem

| Parameter | Meaning | Remember |
|---|---|---|
| `root=/dev/mmcblk0p2` | By name | Names can change with probe order |
| `root=PARTUUID=…` | By partition table | Stable; works without an initramfs |
| `root=UUID=…` | By filesystem UUID | **Initramfs only** |
| `rootfstype=erofs` | Driver, or a list with commas | Without it, every built-in type is tried |
| `rootwait`, `rootwait=10` | Wait for the device; optional limit in seconds | Needed for eMMC, SD, and USB |
| `rootflags=…` | Filesystem options | Same syntax as `-o` |
| `ro`, `rw` | Initial state; `ro` is the default | Init remounts it later |

::: embedded
The driver of the disk **and** the filesystem must be built in. A module on the root filesystem cannot load itself.
:::

::: notes
mount_root_generic() tries each type in turn. EINVAL and EACCES mean "try the next one"; any other error panics with "Unable to mount root fs" after it prints the partition list. If all types fail for rw, it retries everything with SB_RDONLY. wait_for_root() polls every 5 ms until early_lookup_bdev() succeeds. With rootwait and a wrong name, the board waits forever, which looks like a hang. On a product, use rootwait= with a limit plus panic=5, so that the bootloader can try the other slot. An impossible syntax, such as UUID= without an initramfs, disables the wait with "Disabling rootwait; root= is invalid."
:::

## systemd turns fstab lines into units with dependencies

```text
# /etc/fstab
PARTUUID=…-03  /data  ext4  noatime,nosuid,nodev,nofail,x-systemd.device-timeout=5s  0 2
```

| Option | Effect on `data.mount` |
|---|---|
| `nofail` | Boot continues when the mount fails |
| `x-systemd.device-timeout=5s` | Wait for the device 5 s instead of the default 90 s |
| `x-systemd.automount` | Mount at the first access; boot does not wait |
| `_netdev` | Order after the network, not with local filesystems |
| `x-systemd.growfs` | Grow the filesystem to the partition at mount time |

::: warning
Without `nofail`, one missing data partition stops the boot in emergency mode. On a board without a console, this is a dead product.
:::

::: notes
systemd-fstab-generator writes the units to /run/systemd/generator. A unit name comes from the path: /var/log becomes var-log.mount. A service that needs the mount should declare RequiresMountsFor=/data, not a guess on the unit name. nofail also removes the ordering before local-fs.target, so a service may start before the mount is present, and write into the empty directory below: RequiresMountsFor= solves this too. This slide is from the systemd documentation (systemd.mount and systemd-fstab-generator manual pages); it was not run, because the lab VM has no systemd.
:::

## Few mount options change safety, speed, or flash wear

| Option | Gain | Price |
|---|---|---|
| `noatime` | No metadata write after a read | Few programs need atime |
| `commit=30` (ext4, default 5) | Fewer journal writes | Up to 30 s of new data lost |
| `data=writeback` (ext4) | Less ordering work | Stale blocks in files after a crash |
| `nobarrier` (ext4) | Faster `fsync()` | **Corruption** after a power cut |
| `discard` | SSD and eMMC know the free blocks | Latency; prefer `fstrim` weekly |
| `errors=remount-ro` (ext4) | Stops damage early | The application must handle `EROFS` |
| `compress=zstd` (Btrfs), `compr=` (UBIFS) | Fewer flash writes | CPU time |

::: notes
The default commit interval is JBD2_DEFAULT_MAX_COMMIT_AGE, 5 seconds, in include/linux/jbd2.h. The value matters only for data without fsync(): an application that calls fsync() does not lose data with commit=30. relatime is the kernel default since 2.6.30, so noatime saves at most about one update per file per day, plus one after each modification. F2FS enables discard by default on devices that support it. sync and dirsync are the worst options for flash: each small write becomes a full journal transaction. Appendix D has the complete tables. Module 13 measures the effect of some of these options.
:::

## A mounted filesystem can be changed, grown, frozen, and copied

| Operation | Command | Kernel path |
|---|---|---|
| Remount | `mount -o remount,ro /data` | `reconfigure_super()` |
| Grow | `lvextend`, then `resize2fs /dev/vg/data` | `EXT4_IOC_RESIZE_FS` |
| Freeze | `fsfreeze -f /data` | `FIFREEZE`, `freeze_super()` |
| Snapshot | `lvcreate -s -n snap vg/data` | Device mapper freezes for you |

```console
# lvcreate -s -L 64M -n snap vg/data       (then /mnt/a/f changes from v1 to v2)
# mount -o ro /dev/vg/snap /mnt/c ; cat /mnt/c/f /mnt/a/f
v1
v2
```

::: notes
Remount to ro fails with EBUSY when a file is open for writing: sb_prepare_remount_readonly() in fs/namespace.c counts the writers. ext4 can grow while mounted, but shrinks only when unmounted; XFS never shrinks in practice. freeze_super() stops in stages: new writes, then page faults, then the filesystem internals, after a sync_filesystem(). Writers sleep in state D until the thaw, so never freeze the filesystem that holds your shell or your log. Device mapper calls bdev_freeze() when it suspends a table, which reaches the same function: an LVM snapshot of a mounted ext4 is therefore consistent and needs no journal replay. The kernel log of this snapshot mount had no recovery message. During an fsfreeze in the lab, a writer was in state D in percpu_rwsem_wait, and a remount failed with "mount point is busy": reconfigure_super() returns EBUSY for a frozen superblock.
:::

## The error message of mount(8) is only half of the story

| Message | Errno | First thing to check |
|---|---|---|
| `unknown filesystem type 'x'` | `ENODEV` | `/proc/filesystems`, then the module (Module 11) |
| `wrong fs type, bad option, bad superblock…` | `EINVAL` | `dmesg`, `blkid -p`, the text after `fsconfig() failed` |
| `Structure needs cleaning` | `EUCLEAN` | `fsck` on the unmounted device |
| `already mounted or mount point busy` | `EBUSY` | `findmnt -S`, `lsblk`: another holder |
| `write-protected`, `cannot mount … read-only` | `EACCES`, `EROFS` | `blockdev --getro`, journal, lock switch |

```console
# mount -o comit=30 /dev/vda /mnt/c
mount: /mnt/c: fsconfig() failed: ext4: Unknown parameter 'comit'.
# mount -o ro /dev/vda /mnt/b              (already mounted rw on /mnt/a)
mount: /mnt/b: /dev/vda already mounted on /mnt/a.
      * vda: Can't mount, would change RO state
```

::: notes
Since the filesystem context API, a driver can return a text with the error. Recent versions of util-linux print it; for others, and for messages that go to printk only, read dmesg. The output is from util-linux 2.41, without its generic dmesg hint. Some codes mislead: mounting /etc/passwd as ext4 gave "Cannot allocate memory", because the loop device was smaller than a superblock; only dmesg had "unable to read superblock". An error at run time is a different case. ext4_handle_error() aborts the journal and sets EXT4_FLAGS_EMERGENCY_RO; in 7.4 it deliberately does not set SB_RDONLY, because it does not hold s_umount. In the lab, an error table under ext4 gave: rw,relatime,errors=remount-ro,emergency_ro in /proc/mounts, and "Remounting filesystem read-only" in dmesg. A remount cannot repair this state: unmount, run e2fsck, and find out why the device failed.
:::

## Lab 09: a read-only root that rejects a modified block

1. Build an EROFS image, its dm-verity hash tree, and a data partition
2. Mount the stack: verity, EROFS, ext4 or tmpfs, then overlayfs
3. Run a shell with this stack as its root directory
4. Change one byte on the raw partition, below dm-verity

```console
flip one byte at offset 4673056 of /dev/vda1 (block 1140)
# cat /mnt/root/usr/share/calibration.txt
cat: /mnt/root/usr/share/calibration.txt: Input/output error
device-mapper: verity: 253:1: data block 1140 is corrupted
```

`labs/lab09/README.md`: 45 minutes.

::: notes
The output is from the lab VM. Ask the class to predict step 4 before the run: does the mount fail, or the read? The mount succeeds, because verification is per block and lazy. Discuss what the product should do next: restart_on_corruption and panic_on_corruption are dm-verity options, but without an A/B scheme they create a reboot loop. verity_handle_err() in drivers/md/dm-verity-target.c implements the choice.
:::

## Key takeaways

- libmount finds the source, the type, and the helper; the kernel only gets the result
- One block device has one superblock: a second mount shares it, and its ro state
- `ro` does not mean "no write": journal recovery runs first
- UBIFS, tmpfs, and overlayfs have no block device; their mounts take another path
- dm-verity protects the lower layer only: treat the upper layer as untrusted
- Without an initramfs: built-in drivers, `PARTUUID=`, and a limited `rootwait=`
- Read `dmesg` before you change an option

::: notes
Next: Module 10 replaces the block device with a server. Come back to Module 08 for the mount API and for propagation, and to Appendix D for the complete option tables. A good homework: draw the stack of your own product, from the partition to the root dentry, and mark for each layer who verifies its content and what happens when the check fails.
:::

## Quiz

1. You mount an SD card image from a crashed board with `-o ro`. Its checksum has changed afterward. Why?
2. `/dev/sda1` is mounted rw on `/a`. What does `mount -o ro /dev/sda1 /b` do?
3. A board boots with an initramfs, but not without it. The command line has `root=UUID=…`. What is wrong?
4. Reading one file on a dm-verity root returns `EIO`; the rest works. What happened?
5. `/proc/mounts` still shows `rw` for ext4, but each write fails with `EROFS`. How can that be?

::: notes
1. Journal recovery wrote to the device: ext4_load_journal() enables writes during recovery. Work on a copy, or set the loop device read-only and use noload.

2. It fails with EBUSY: the existing superblock is rw, and get_tree_bdev_flags() refuses to change it. For a read-only view, use a bind mount: mount -o bind,ro /a /b.

3. early_lookup_bdev() knows PARTUUID=, PARTLABEL=, device names, and numbers. A filesystem UUID needs user space. Use PARTUUID=.

4. One data block does not match the hash tree. dm-verity verifies each block when it is read. Look for "data block N is corrupted" in dmesg.

5. ext4 detected an error and set its emergency read-only flag, without SB_RDONLY. Read dmesg, unmount, run e2fsck.
:::
