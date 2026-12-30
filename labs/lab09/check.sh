#!/bin/sh
# check.sh - lab 09: the verity + EROFS + overlayfs stack works, and rejects a modified block.
# LAB_DIR=start checks your own version.
# SPDX-License-Identifier: GPL-2.0-only
# shellcheck disable=SC2086,SC2317
cd "$(dirname "$0")" || exit 1
s="sh ${LAB_DIR:-solution}/secure-root.sh"
n=0 failed=0
ok() { # ok TEXT COMMAND...
	text=$1; shift; n=$((n + 1))
	if "$@" > /tmp/check.out 2>&1; then echo "ok $n - $text"
	else echo "FAIL $n - $text"; sed 's/^/    /' /tmp/check.out; failed=1; fi
}
not() { ! "$@"; }
cal=/mnt/root/usr/share/calibration.txt

ok "image, hash tree and data partition are created" $s build
ok "the stack mounts" $s open
findmnt -n -R -o TARGET,SOURCE,FSTYPE /mnt
ok "the lower layer is EROFS on dm-verity" \
	test "$(findmnt -n -o SOURCE,FSTYPE /mnt/ro | tr -s ' ')" = "/dev/mapper/vroot erofs"
ok "the lower layer cannot become writable" not mount -o remount,rw /mnt/ro
ok "a write in the merged view succeeds" sh -c 'echo changed > /mnt/root/etc/release'
ok "the write went to the upper layer" grep -q changed /mnt/rw/upper/etc/release
ok "the image still has the original" grep -q "version 1" /mnt/ro/etc/release
ok "a program runs with the stack as its root" sh -c "$s enter cat /etc/release | grep -q changed"

$s close; ok "the stack mounts again" $s open
ok "the change survived, on the data partition" grep -q changed /mnt/root/etc/release
$s close; ok "the stack mounts with a volatile layer" $s open tmpfs
ok "the original content is back" grep -q "version 1" /mnt/root/etc/release
ok "the calibration file is readable" cmp /tmp/secure-root/tree/usr/share/calibration.txt $cal

$s close
$s corrupt usr/share/calibration.txt
dmesg -C
ok "the stack still mounts: verification is per block, at read time" $s open tmpfs
ok "reading the modified file fails with an I/O error" \
	sh -c "cat $cal 2>&1 > /dev/null | tee /dev/stderr | grep -q 'Input/output error'"
sed 's/^/    /' /tmp/check.out
ok "the kernel names the block" sh -c 'dmesg | grep "device-mapper: verity:.*data block .* is corrupted"'
dmesg | grep verity | head -n 2
ok "the device status is C, corrupted" sh -c 'dmsetup status vroot | grep -q "verity C"'
ok "other files are still readable" grep -q "version 1" /mnt/root/etc/release
$s close
ok "a wrong root hash is rejected" \
	not env ROOTHASH="$(printf '%064d' 0)" $s open tmpfs
$s close
exit $failed
