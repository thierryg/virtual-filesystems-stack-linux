#!/bin/sh
# run.sh - build uring_zc, and read one file with and without zero-copy. Lab VM, root.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd "$(dirname "$0")"
modprobe fuse 2>/dev/null || true
echo Y > /sys/module/fuse/parameters/enable_uring
t=$(mktemp -d); mkdir -p "$t/mnt" "$t/khdr/linux"
trap 'umount -l "$t/mnt" 2>/dev/null || true; rm -rf "$t"' EXIT
# The distribution's fuse.h is older than the running kernel: take the kernel's own.
cp "/lib/modules/$(uname -r)/build/include/uapi/linux/fuse.h" "$t/khdr/linux/"
make -s KHDR="$t/khdr"
dd if=/dev/urandom of="$t/backing" bs=1M count=8 status=none

for mode in zero-copy copy; do
	echo "== $mode"
	./uring_zc "$t/backing" "$t/mnt" "$mode" > "$t/log" &
	server=$!
	i=0
	until grep -q queues "$t/log" || [ $i -ge 50 ]; do sleep 0.1; i=$((i + 1)); done
	echo 3 > /proc/sys/vm/drop_caches
	cmp "$t/backing" "$t/mnt/data" && echo "content is identical"
	umount "$t/mnt"
	wait $server
	cat "$t/log"
	case $mode in
	zero-copy) grep -q '^reads: [1-9][0-9]* zero-copy, 0 copied' "$t/log" ;;
	copy)	   grep -q '^reads: 0 zero-copy, [1-9]' "$t/log" ;;
	esac || { echo "FAIL: unexpected path"; exit 1; }
done
echo "PASS uring_zc"
