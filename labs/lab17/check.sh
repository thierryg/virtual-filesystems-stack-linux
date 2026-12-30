#!/bin/sh
# check.sh [DIR] - Lab 17: test the FUSE server of DIR, by default the finished one.
# Runs as root in the lab VM, from /work.
# shellcheck disable=SC1091,SC2154,SC2119
# SPDX-License-Identifier: GPL-2.0-only
cd /work || exit 1
export TINYFS_FUSE="/work/${1:-src/05-tinyfs-fuse}"
. tests/tinyfs-lib.sh
gate() {
    [ "$failures" -ne 0 ] || return 0
    echo "Correct this first: $*"
    umount "$mnt" 2> /dev/null
    exit 1
}
free() { stat -f -c '%f %d' "$mnt"; }

step "build with sanitizers"
build
modprobe fuse 2> /dev/null
make -s -C "$fuse_dir" SAN=1 || die "build"
export ASAN_OPTIONS=detect_leaks=0

step "task 1: files and directories can be read back"
mkimage "$tmp/img" 32M
mount_fuse "$tmp/img" || die "mount"
touch "$mnt/x" && rm "$mnt/x"              # the root directory gets its first block
empty=$(free)
head -c 300000 /dev/urandom > "$tmp/data"
mkdir "$mnt/d"; cp "$tmp/data" "$mnt/d/f"
echo 3 > /proc/sys/vm/drop_caches
cmp "$tmp/data" "$mnt/d/f" || fail "contents"
gate "tfs_map()"

step "task 2: truncate"
truncate -s 5000 "$mnt/d/f"; truncate -s 20000 "$mnt/d/f"
echo 3 > /proc/sys/vm/drop_caches
{ head -c 5000 "$tmp/data"; head -c 15000 /dev/zero; } | cmp - "$mnt/d/f" || fail "old data after the end"
[ "$(stat -c %b "$mnt/d/f" 2>&1)" = 16 ] || fail "$(stat -c %b "$mnt/d/f" 2>&1) sectors instead of 16"
gate "tfs_truncate()"

step "task 3: unlink, with the file closed and with the file open"
exec 3< "$mnt/d/f"
rm "$mnt/d/f"
[ "$(head -c 5000 <&3 | wc -c)" -eq 5000 ] || fail "an open file has lost its data"
exec 3<&-
rmdir "$mnt/d"
n=0; while [ "$(free)" != "$empty" ] && [ $n -lt 30 ]; do sleep 0.1; n=$((n + 1)); done
echo "free blocks and inodes: $(free), at the beginning: $empty"
[ "$(free)" = "$empty" ] || fail "space is lost"
unmount; fsck "$tmp/img"
gate "drop_link()"

step "task 4: link counts after a move of directories"
mkimage "$tmp/img" 32M
mount_fuse "$tmp/img" || die "mount"
mkdir -p "$mnt/a/x" "$mnt/b/y" "$mnt/a/z"
mv "$mnt/a/x" "$mnt/b/x"; mv "$mnt/a/z" "$mnt/a/w"; mv -T "$mnt/b/x" "$mnt/b/y"
echo "links of a and b: $(stat -c %h "$mnt/a" "$mnt/b" | xargs)"
unmount; fsck "$tmp/img"
gate "do_rename()"

for opts in "timeout=0" "" "timeout=3600,keep_cache,writeback"; do
    step "differential test, options '${opts:-default}'"
    mkimage "$tmp/img" 64M
    mount_fuse "$tmp/img" "$opts" || die "mount"
    rm -rf "$ref" && mkdir "$ref"
    python3 tests/difftest.py "$ref" "$mnt" --seed 17 --ops 1500 --drop-caches || fail "difftest"
    unmount; fsck "$tmp/img"
done
finish "lab 17"
