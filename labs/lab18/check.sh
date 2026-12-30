#!/bin/sh
# check.sh [DIR] - Lab 18: test the kernel module of DIR, by default the finished one.
# Runs as root in the lab VM, from /work.
# shellcheck disable=SC1091,SC2154,SC2015
# SPDX-License-Identifier: GPL-2.0-only
cd /work || exit 1
export TINYFS_MODULE="/work/${1:-src/07-tinyfs-kernel/step4}"
. tests/tinyfs-lib.sh
gate() {
    [ "$failures" -ne 0 ] || return 0
    echo "Correct this first: $*"
    umount "$mnt" 2> /dev/null; rmmod ramblk tinyfs 2> /dev/null
    exit 1
}
free() { stat -f -c '%f %d' "$mnt"; }

step "build and load"
build fuse kernel
gate "compiler warnings"

step "task 1: files can be written"
mkimage "$tmp/img" 64M
mount_kernel "$tmp/img" || die "mount"
touch "$mnt/x" && rm "$mnt/x"              # the root directory gets its first block
empty=$(free)
head -c 300000 /dev/urandom > "$tmp/data"
cp "$tmp/data" "$mnt/f" || fail "write"
sync; echo 3 > /proc/sys/vm/drop_caches
cmp "$tmp/data" "$mnt/f" || fail "contents"
[ "$(stat -c %b "$mnt/f" 2>&1)" = 592 ] || fail "$(stat -c %b "$mnt/f" 2>&1) sectors instead of 592"
gate "tinyfs_get_block()"

step "task 2: truncate"
truncate -s 5000 "$mnt/f"; truncate -s 20000 "$mnt/f"
sync; echo 3 > /proc/sys/vm/drop_caches
{ head -c 5000 "$tmp/data"; head -c 15000 /dev/zero; } | cmp - "$mnt/f" || fail "old data after the end"
[ "$(stat -c %b "$mnt/f" 2>&1)" = 16 ] || fail "$(stat -c %b "$mnt/f" 2>&1) sectors instead of 16"
gate "tinyfs_setsize()"

step "task 3: unlink gives the space back"
exec 3< "$mnt/f"
rm "$mnt/f"
[ "$(wc -c <&3)" -eq 20000 ] || fail "an open file has lost its data"
exec 3<&-
echo "free blocks and inodes: $(free), at the beginning: $empty"
[ "$(free)" = "$empty" ] || fail "space is lost"
unmount; fsck "$tmp/img"
gate "tinyfs_evict_inode()"

step "task 4: fsync() and a power cut"
make -s -C src/08-ramblk-kernel > "$tmp.build" 2>&1 || die "ramblk does not build"
insmod src/08-ramblk-kernel/ramblk.ko size_mb=64 wcache=1 || die "insmod ramblk"
power=/sys/kernel/debug/ramblk0/power
"$common/mkfs.tinyfs" -q /dev/ramblk0 || die "mkfs"
mount -t tinyfs /dev/ramblk0 "$mnt" || die "mount"
python3 -c "
import os
f = os.open('$mnt/durable', os.O_RDWR | os.O_CREAT); os.write(f, b'D' * 100000); os.fsync(f)
d = os.open('$mnt', os.O_RDONLY); os.fsync(d)"
echo 0 > $power; umount "$mnt"; echo 1 > $power
python3 "$common/tinyfsck.py" /dev/ramblk0 || fail "inconsistent after the power cut"
mount -t tinyfs -o ro /dev/ramblk0 "$mnt" || die "mount after the power cut"
head -c 100000 /dev/zero | tr '\0' D | cmp - "$mnt/durable" || fail "data is lost"
umount "$mnt"; rmmod ramblk
gate "tinyfs_fsync()"

step "both versions, in turns, on one image"
mkimage "$tmp/img" 64M
rm -rf "$ref" && mkdir "$ref"
for run in 1 2 3 4; do
    [ $((run % 2)) -eq 0 ] && kind=fuse || kind=kernel
    "mount_$kind" "$tmp/img" || die "mount $kind"
    python3 tests/difftest.py --compare-only "$ref" "$mnt" || fail "$kind reads another tree"
    mkdir "$ref/$run" "$mnt/$run"
    python3 tests/difftest.py "$ref/$run" "$mnt/$run" --seed "18$run" --ops 800 --drop-caches \
        || fail "difftest with $kind"
    unmount; fsck "$tmp/img"
done
gate "see the differential test"

step "task 5: the kernel log is silent"
rmmod tinyfs || fail "rmmod"
check_dmesg
gate "the lock order: read the whole report in dmesg"
finish "lab 18"
