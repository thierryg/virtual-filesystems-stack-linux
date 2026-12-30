#!/bin/sh
# fsync-trace.sh - count the block requests of 100 overwrites of 4 KiB, each with fsync(),
# for the kernel module and for the FUSE server. The counts do not depend on the load.
#   VM_KERNEL=perf docker/lab/run.sh 'sh src/07-tinyfs-kernel/fsync-trace.sh'
# SPDX-License-Identifier: GPL-2.0-only
set -eu
src=$(cd "$(dirname "$0")/.." && pwd) disk=/dev/vda mnt=/mnt/trace
mkdir -p "$mnt"
make -s -C "$src/04-tinyfs-common"; make -s -C "$src/05-tinyfs-fuse"
make -s -C "$src/07-tinyfs-kernel/step4" > /tmp/trace.build 2>&1
insmod "$src/07-tinyfs-kernel/step4/tinyfs.ko"; modprobe fuse 2> /dev/null || true
cat > /tmp/overwrite.py <<'PY'
import os, sys
fd = os.open(sys.argv[1], os.O_RDWR | os.O_CREAT)
os.pwrite(fd, b"x" * 4096 * 200, 0)
os.sync()
if len(sys.argv) > 2:
    for i in range(100):
        os.pwrite(fd, b"y" * 4096, i * 2 * 4096)
        os.fsync(fd)
PY
for kind in kernel fuse; do
    "$src/04-tinyfs-common/mkfs.tinyfs" -q -s 256M "$disk"
    if [ $kind = kernel ]; then mount -t tinyfs "$disk" "$mnt"
    else "$src/05-tinyfs-fuse/tinyfs-fuse" "$disk" "$mnt"; fi
    python3 /tmp/overwrite.py "$mnt/f"
    echo "== $kind: requests by type (F = flush, W = write, S = synchronous)"
    bpftrace -e 'tracepoint:block:block_rq_issue { @[args.rwbs] = count(); }' \
        -c "python3 /tmp/overwrite.py $mnt/f trace" | grep '^@'
    umount "$mnt"; while pgrep -x tinyfs-fuse > /dev/null; do sleep 0.1; done
done
rmmod tinyfs
