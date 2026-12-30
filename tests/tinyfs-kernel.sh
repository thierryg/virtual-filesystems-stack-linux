#!/bin/sh
# tinyfs-kernel.sh - tests of the kernel module, for the debug kernel (KASAN, lockdep).
#   VM_TIMEOUT=900 docker/lab/run.sh 'sh tests/tinyfs-kernel.sh [seeds]'
# shellcheck disable=SC1091,SC2154,SC2015,SC2181
# SPDX-License-Identifier: GPL-2.0-only
cd /work || exit 1
. tests/tinyfs-lib.sh
seeds=${1:-1 2 3}
disk=/dev/vda
build kernel
mkdisk() { "$common/mkfs.tinyfs" -q "$@" "$disk" || die "mkfs"; }
mountdisk() { mount -t tinyfs ${1:+-o "$1"} "$disk" "$mnt" || die "mount $1"; }

step "mount options, statistics, remount"
mkdisk -s 256M
mountdisk errors=remount-ro
grep " $mnt " /proc/mounts | grep -q 'errors=remount-ro' || fail "show_options"
mount -o remount,errors=continue "$mnt" || fail "remount"
grep " $mnt " /proc/mounts | grep -q 'errors=' && fail "option is still shown"
echo hello > "$mnt/f"
mount -o remount,ro "$mnt" || fail "remount ro"
fsck "$disk"                              # a read-only remount leaves a clean image
( echo x > "$mnt/g" ) 2>/dev/null && fail "write on a read-only mount"
mount -o remount,rw "$mnt" || fail "remount rw"
echo again >> "$mnt/f"
exec 3< "$mnt/f"; exec 4> "$mnt/w"
mount -o remount,ro "$mnt" 2>/dev/null && fail "remount ro with a file open for writing"
exec 3<&- 4>&-
df -h "$mnt" | tail -n 1
mount -o remount,nosuchoption "$mnt" 2>/dev/null && fail "unknown option accepted"
unmount; fsck "$disk"

for seed in $seeds; do
    step "differential test, seed $seed"
    mkdisk -s 256M; mountdisk
    rm -rf "$ref" && mkdir "$ref"
    python3 tests/difftest.py "$ref" "$mnt" --seed "$seed" --ops 4000 --drop-caches || fail "difftest"
    unmount; fsck "$disk"; mountdisk ro
    python3 tests/difftest.py --compare-only "$ref" "$mnt" || fail "contents after a new mount"
    unmount
done

step "bytes stored after the end of a file through mmap() never become file data"
mkdisk -s 64M; mountdisk
python3 - "$mnt/tail" <<'PY' || fail "tail"
import os, sys
sys.path.insert(0, "/work/tests")
from difftest import Differ
for how in ("write", "truncate"):
    fd = os.open(sys.argv[1], os.O_RDWR | os.O_CREAT | os.O_TRUNC)
    os.write(fd, b"x" * 5000)
    Differ.mmap_tail(fd, 5000, 0, b"y")
    os.pwrite(fd, b"z", 20000) if how == "write" else os.ftruncate(fd, 20001)
    assert os.pread(fd, 8192, 5000) == bytes(8192), how
    os.close(fd)
PY
unmount; fsck "$disk"

step "four writers at once, with memory pressure and sync"
mkdisk -s 1G; mountdisk
rm -rf "$ref" && mkdir "$ref"
for i in 1 2 3 4; do
    mkdir "$ref/$i" "$mnt/$i"
    python3 tests/difftest.py "$ref/$i" "$mnt/$i" --seed "9$i" --ops 2500 > "$tmp/log$i" 2>&1 &
    pids="${pids:-} $!"
done
( while [ -e "$ref" ] && [ ! -e "$tmp/stop" ]; do sync; echo 3 > /proc/sys/vm/drop_caches; sleep 0.3; done ) &
for pid in $pids; do wait "$pid" || fail "a writer"; done
touch "$tmp/stop"; wait; rm "$tmp/stop"; pids=
cat "$tmp"/log[1-4]
dd if=/dev/zero of="$mnt/large" bs=1M count=700 status=none || fail "large file"
unmount; fsck "$disk"

step "fsync() and a power cut: ramblk loses what was not flushed"
make -s -C src/08-ramblk-kernel > "$tmp.build" 2>&1 || { cat "$tmp.build"; die "ramblk does not build"; }
insmod src/08-ramblk-kernel/ramblk.ko size_mb=128 wcache=1 || die "insmod ramblk"
power=/sys/kernel/debug/ramblk0/power
disk=/dev/ramblk0; mkdisk; mountdisk
python3 - "$mnt" <<'PY' || fail "fsync"
import os, sys
root = sys.argv[1]
def put(name, sync):
    fd = os.open(root + "/" + name, os.O_RDWR | os.O_CREAT)
    os.pwrite(fd, name.encode() * 20000, 50000)
    if sync:
        os.fsync(fd)
    os.close(fd)
put("durable", True)
d = os.open(root, os.O_RDONLY)
os.fsync(d)                                 # the name is in the directory
put("volatile", False)
PY
cp "$mnt/durable" "$tmp/durable"
echo 0 > $power                             # everything in the volatile cache is lost
umount "$mnt"                               # its writes fail: the clean flag cannot be set
echo 1 > $power
python3 "$common/tinyfsck.py" "$disk" || fail "inconsistent after a power cut"
mountdisk ro
cmp "$tmp/durable" "$mnt/durable" || fail "data after a power cut"
[ ! -e "$mnt/volatile" ] || echo "(the unsynced file has survived)"
umount "$mnt"
rmmod ramblk || fail "rmmod ramblk"
disk=/dev/vda

step "disk full: write(), then a store to a hole of a shared mapping"
mkdisk -s 8M; mountdisk
truncate -s 1M "$mnt/hole"
dd if=/dev/zero of="$mnt/big" bs=64k 2> "$tmp/dd" && fail "no error on a full disk"
grep -q 'No space left' "$tmp/dd" || fail "wrong error: $(cat "$tmp/dd")"
python3 -c "
import mmap, sys
with open('$mnt/hole', 'r+b') as f, mmap.mmap(f.fileno(), 0) as m:
    m[0] = 1" 2>/dev/null
[ $? -eq 135 ] || fail "no SIGBUS for a hole that cannot be filled"
rm "$mnt/big"; echo ok > "$mnt/small" || fail "space is not usable again"
unmount; fsck "$disk"

step "16 extents: a file that is too fragmented"
mkdisk -s 64M; mountdisk
python3 - "$mnt/frag" <<'PY' || fail "extents"
import errno, os, sys
fd = os.open(sys.argv[1], os.O_RDWR | os.O_CREAT)
for i in range(16):
    os.pwrite(fd, b"a", i * 8192)
try:
    os.pwrite(fd, b"a", 16 * 8192)
    sys.exit("17 extents")
except OSError as e:
    assert e.errno == errno.EFBIG, e
os.pwrite(fd, b"b" * 4096, 4096)            # fill a hole: two extents become one
os.pwrite(fd, b"a", 16 * 8192)
PY
unmount; fsck "$disk"

step "unlinked open files, freeze, no space for inodes"
mkdisk -s 64M -N 64; mountdisk
: > "$mnt/gone"; rm "$mnt/gone"           # the directory gets its first block
before=$(stat -f -c '%f %d' "$mnt")
exec 3> "$mnt/gone"; dd if=/dev/zero bs=64k count=16 status=none >&3; rm "$mnt/gone"
[ "$(stat -f -c '%f %d' "$mnt")" != "$before" ] || fail "freed too early"
exec 3>&-
sync; [ "$(stat -f -c '%f %d' "$mnt")" = "$before" ] || fail "space is lost"
fsfreeze -f "$mnt" || fail "freeze"; fsck "$disk"; fsfreeze -u "$mnt" || fail "thaw"
i=0; while true 2>/dev/null > "$mnt/n$i"; do i=$((i + 1)); done
[ $i -eq 62 ] || fail "$i inodes instead of 62"
unmount; fsck "$disk"

step "damaged images"
sh tests/tinyfs-crafted.sh kernel || fail "damaged images"

step "memory leaks"
rmmod tinyfs || fail "rmmod"
echo scan > /sys/kernel/debug/kmemleak; sleep 6; echo scan > /sys/kernel/debug/kmemleak
grep -B2 -A12 tinyfs /sys/kernel/debug/kmemleak && fail "kmemleak"
check_dmesg
finish "kernel module"
