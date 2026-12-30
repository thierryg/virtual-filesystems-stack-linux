#!/bin/sh
# tinyfs-interop.sh - equivalence of the two versions: each one continues the work of the
# other on the same image, and tinyfsck.py runs after each unmount.
#   docker/lab/run.sh 'sh tests/tinyfs-interop.sh [rounds]'
# shellcheck disable=SC1091,SC2154,SC2015,SC2181
# SPDX-License-Identifier: GPL-2.0-only
cd /work || exit 1
. tests/tinyfs-lib.sh
rounds=${1:-3}
build fuse kernel

mkimage "$tmp/img" 128M
rm -rf "$ref" && mkdir "$ref"
seed=100
for round in $(seq "$rounds"); do
    for writer in fuse kernel; do
        seed=$((seed + 1))
        step "round $round: write with $writer"
        "mount_$writer" "$tmp/img" || die "mount"
        # Each run works in its own directory, below everything that the others wrote.
        mkdir "$ref/run$seed" "$mnt/run$seed"
        python3 tests/difftest.py "$ref/run$seed" "$mnt/run$seed" --seed "$seed" --ops 1500 \
            || fail "difftest"
        # Change the previous run too: remove a part, extend, truncate, and rename.
        prev=run$((seed - 1))
        if [ -d "$ref/$prev" ]; then
            for d in "$ref" "$mnt"; do
                find "$d/$prev" -type f | LC_ALL=C sort | awk 'NR % 3 == 0' | xargs -r rm
                find "$d/$prev" -type f | LC_ALL=C sort | awk 'NR % 3 == 1' | while read -r f; do
                    echo "appended by $writer" >> "$f"; done
                find "$d/$prev" -type f | LC_ALL=C sort | awk 'NR % 5 == 0' | xargs -r truncate -s -100
                mv "$d/$prev" "$d/moved$seed"
            done
        fi
        unmount
        fsck "$tmp/img"
        for reader in fuse kernel; do
            step "round $round: read with $reader"
            "mount_$reader" "$tmp/img" ro || die "mount"
            python3 tests/difftest.py --compare-only "$ref" "$mnt" || fail "$writer to $reader"
            unmount
        done
    done
done
step "remove everything with the kernel version"
mount_kernel "$tmp/img" || die "mount"
rm -rf "${mnt:?}"/*
free=$(stat -f -c '%f %b' "$mnt")
unmount
fsck "$tmp/img"
echo "free and total blocks after the removal: $free"
rmmod tinyfs
check_dmesg
finish "both versions are equivalent"
