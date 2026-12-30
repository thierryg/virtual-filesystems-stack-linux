#!/bin/sh
# tinyfs-steps.sh - tests of the intermediate steps 1 to 3 of the port, and of the variant
# with a wrong lock order. Step 4 has its own test, tinyfs-kernel.sh.
# shellcheck disable=SC1091,SC2154,SC2015,SC2034
# SPDX-License-Identifier: GPL-2.0-only
cd /work || exit 1
. tests/tinyfs-lib.sh
steps=$here/src/07-tinyfs-kernel

step "an image written by the FUSE version"
build fuse
mkimage "$tmp/base" 32M
mount_fuse "$tmp/base" || die "mount"
rm -rf "$ref" && mkdir "$ref"
python3 tests/difftest.py "$ref" "$mnt" --seed 5 --ops 1500 || fail "difftest"
unmount; fsck "$tmp/base"

for n in 1 2 3; do
    step "step $n: build, then read the image"
    module_dir=$steps/step$n; build kernel
    cp "$tmp/base" "$tmp/img"
    mount_kernel "$tmp/img" || die "mount"
    python3 tests/difftest.py --compare-only "$ref" "$mnt" || fail "contents"
    case $n in
    1)  touch "$mnt/new" 2>/dev/null && fail "step 1 can write"
        mount -o remount,rw "$mnt" 2>/dev/null
        touch "$mnt/new" 2>/dev/null && fail "step 1 can write after a remount" ;;
    2)  mkdir "$mnt/s2" && touch "$mnt/s2/a" && ln "$mnt/s2/a" "$mnt/s2/b" && mv "$mnt/s2/a" "$mnt/c" \
            && rm "$mnt/s2/b" && rmdir "$mnt/s2" || fail "names"
        mkdir "$mnt/many" && for i in $(seq 200); do : >> "$mnt/many/$i"; done
        [ "$(find "$mnt/many" -type f | wc -l)" -eq 200 ] || fail "200 files"
        find "$mnt" -mindepth 1 -maxdepth 1 -name '[a-f]*' -exec rm -rf {} + || fail "removal" ;;
    3)  mkdir "$ref/s3" "$mnt/s3"
        python3 tests/difftest.py "$ref/s3" "$mnt/s3" --seed 6 --ops 2000 --drop-caches || fail "difftest" ;;
    esac
    unmount; fsck "$tmp/img"
    rmmod tinyfs || fail "rmmod"
    [ $n -ne 3 ] || rm -rf "$ref/s3"
done
check_dmesg

step "the wrong lock order: lockdep must report it"
make -s -C "$steps/step4" clean > /dev/null
make -s -C "$steps/step4" WRONG_LOCK_ORDER=y > "$tmp.build" 2>&1 || { cat "$tmp.build"; die "build"; }
insmod "$steps/step4/tinyfs.ko" || die "insmod"
dmesg -C
mkimage "$tmp/img" 16M; mount_kernel "$tmp/img" || die "mount"
echo hello > "$mnt/f"; truncate -s 0 "$mnt/f"
unmount; rmmod tinyfs
dmesg > "$tmp/lockdep"; mkdir -p out; cp "$tmp/lockdep" out/lockdep.txt
grep -q 'possible circular locking dependency' "$tmp/lockdep" || fail "no report"
make -s -C "$steps/step4" clean > /dev/null
dmesg -C                                  # the report was expected
finish "steps 1 to 3, and lockdep"
