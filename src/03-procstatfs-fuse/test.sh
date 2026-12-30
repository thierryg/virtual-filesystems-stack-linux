#!/bin/sh
# test.sh - checks of procstatfs: snapshots, blocking read, poll, interrupt, shutdown.
# Lab VM, root.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd "$(dirname "$0")"
fail() { echo "FAIL: $*"; exit 1; }
modprobe fuse 2>/dev/null || true
m=$(mktemp -d)
trap 'fusermount3 -u -z "$m" 2>/dev/null || true; rmdir "$m" 2>/dev/null || true' EXIT

./procstatfs -o interval=200 "$m"
[ "$(stat -c %s "$m/memory")" = 0 ] || fail "size"
grep -q '^total_kib [1-9]' "$m/memory" || fail "memory"
[ "$(grep -c '^cpu[0-9]' "$m/cpu")" = "$(nproc)" ] || fail "cpu"
[ "$(dd if="$m/memory" bs=1 2>/dev/null | wc -l)" = 4 ] || fail "byte-by-byte read"
[ "$(cat "$m/ticks" | head -n 3 | grep -c '^tick')" = 3 ] || fail "blocking read"
./poll_ticks "$m/ticks" 5 | grep -c '^tick' | grep -qx 5 || fail "poll"
fusermount3 -u "$m"

./procstatfs -o interval=20000 "$m"
start=$(date +%s)
timeout -s INT 1 cat "$m/ticks" > /dev/null || true
[ $(($(date +%s) - start)) -lt 5 ] || fail "a blocked read must be interruptible"
cat "$m/ticks" > /dev/null 2>&1 &
sleep 0.5
pkill -TERM -x procstatfs
i=0; while pgrep -x procstatfs > /dev/null && [ $i -lt 30 ]; do sleep 0.1; i=$((i + 1)); done
! pgrep -x procstatfs > /dev/null || fail "SIGTERM with a blocked reader"
wait
umount -l "$m" 2>/dev/null || true

./procstatfs -o cached "$m"
[ "$(cat "$m/memory" | wc -c)" = 0 ] || fail "cached mode should show an empty file"
fusermount3 -u "$m"
echo "PASS procstatfs"
