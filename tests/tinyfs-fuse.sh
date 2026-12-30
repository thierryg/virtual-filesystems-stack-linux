#!/bin/sh
# tinyfs-fuse.sh - tests of the FUSE version: differential test for each cache setting,
# files that are unlinked while open, disk full, damaged images, sanitizers.
#   docker/lab/run.sh 'sh tests/tinyfs-fuse.sh [seeds]'
# shellcheck disable=SC1091,SC2154,SC2015,SC2181
# SPDX-License-Identifier: GPL-2.0-only
cd /work || exit 1
. tests/tinyfs-lib.sh
seeds=${1:-1 2}
build fuse
make -s -C "$fuse_dir" clean
make -s -C "$fuse_dir" SAN=1 || die "sanitizer build"    # slower, and it checks each access
export ASAN_OPTIONS=detect_leaks=0

for seed in $seeds; do
    for opts in "timeout=0" "" "timeout=3600,keep_cache,writeback"; do
        step "differential test, seed $seed, options '${opts:-default}'"
        mkimage "$tmp/img" 64M
        mount_fuse "$tmp/img" "$opts" || die "mount"
        rm -rf "$ref" && mkdir "$ref"
        python3 tests/difftest.py "$ref" "$mnt" --seed "$seed" --ops 2500 --drop-caches \
            || fail "difftest"
        unmount
        fsck "$tmp/img"
        mount_fuse "$tmp/img" ro || die "read-only mount"
        python3 tests/difftest.py --compare-only "$ref" "$mnt" || fail "contents after a new mount"
        unmount
    done
done

step "unlinked open file: its space is free after the last close, or after the unmount"
mkimage "$tmp/img" 16M
mount_fuse "$tmp/img" || die "mount"
: > "$mnt/gone"; rm "$mnt/gone"           # the directory gets its first block
before=$(stat -f -c %f "$mnt")
exec 3> "$mnt/gone"
dd if=/dev/zero bs=64k count=16 status=none >&3
rm "$mnt/gone"
[ "$(stat -f -c %f "$mnt")" -lt "$before" ] || fail "freed too early"
exec 3>&-
n=0; while [ "$(stat -f -c %f "$mnt")" != "$before" ] && [ $n -lt 50 ]; do sleep 0.1; n=$((n + 1)); done
[ "$(stat -f -c %f "$mnt")" = "$before" ] || fail "space is lost"
unmount; fsck "$tmp/img"

step "disk full"
mkimage "$tmp/img" 4M
mount_fuse "$tmp/img" || die "mount"
dd if=/dev/zero of="$mnt/big" bs=64k 2> "$tmp/dd" && fail "no error on a full disk"
grep -q 'No space left' "$tmp/dd" || fail "wrong error: $(cat "$tmp/dd")"
rm "$mnt/big"; echo ok > "$mnt/small" || fail "space is not usable again"
unmount; fsck "$tmp/img"

step "damaged images"
sh tests/tinyfs-crafted.sh fuse || fail "damaged images"
check_dmesg
finish "FUSE version"
