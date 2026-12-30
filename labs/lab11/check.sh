#!/bin/sh
# check.sh - verify lab 11: load on demand, load by an ordinary user, and blocking.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")/../.."
make -s -C src/09-mount-api
fail() { echo "FAIL: $*"; exit 1; }
listed() { awk -v f="$1" '$NF == f { found = 1 } END { exit !found }' /proc/filesystems; }
as_user() {
    setpriv --reuid 65534 --regid 65534 --clear-groups unshare --user --map-root-user --mount \
        src/09-mount-api/newmount -v -t "$1" none /mnt
}

if listed xfs; then fail 'xfs is registered before the test'; fi
mkfs.xfs -q -f /dev/vda
mkdir -p /mnt/x
mount /dev/vda /mnt/x
listed xfs || fail 'xfs is not registered after the mount'
[ "$(tail -n 1 /proc/filesystems)" = "$(printf '\txfs')" ] || fail 'xfs is not the last line'
echo 'ok: mount loaded xfs, and the new type is at the end of the list'
umount /mnt/x
modprobe -r xfs
if listed xfs; then fail 'xfs is still registered after modprobe -r'; fi
echo 'ok: modprobe -r removed the line'

if as_user btrfs; then fail 'an ordinary user mounted btrfs'; fi
listed btrfs || fail 'the ordinary user did not load btrfs'
echo 'ok: an ordinary user loaded btrfs without mounting it'
modprobe -r btrfs

cp labs/lab11/solution/block-filesystems.conf /etc/modprobe.d/
before=$(cat /proc/filesystems)
if mount -t xfs /dev/vda /mnt/x; then fail 'xfs mounted although it is blocked'; fi
if as_user btrfs; then fail 'btrfs mounted although it is blocked'; fi
if modprobe xfs; then fail 'an explicit modprobe loaded xfs'; fi
[ "$before" = "$(cat /proc/filesystems)" ] || fail '/proc/filesystems changed'
echo 'ok: both modules are blocked'
sh labs/lab11/solution/fs-audit.sh > /tmp/audit
grep -qx 'xfs blocked' /tmp/audit || fail 'the audit does not report xfs as blocked'
grep -qx 'f2fs loadable' /tmp/audit || fail 'the audit does not report f2fs as loadable'
grep -qx 'ext4 registered' /tmp/audit || fail 'the audit does not report ext4 as registered'
awk '{ n[$2]++ } END { for (s in n) print "audit:", n[s], s }' /tmp/audit
echo 'PASS lab11'
