#!/bin/bash
# init.sh - PID 1 of the lab VM: mount, run the command left in /work/out/cmd, power off.
# SPDX-License-Identifier: GPL-2.0-only
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin HOME=/root TERM=${TERM:-linux}
mount -t proc proc /proc
mount -t sysfs sys /sys
mount -t devtmpfs dev /dev 2>/dev/null
mkdir -p /dev/pts /dev/shm
mount -t devpts devpts /dev/pts
mount -t tmpfs shm /dev/shm
mount -t tmpfs tmp /tmp
mount -t tmpfs run /run
mount -t tmpfs mnt /mnt
mount -t cgroup2 cgroup2 /sys/fs/cgroup
mount -t debugfs debug /sys/kernel/debug
mount -t tracefs trace /sys/kernel/tracing 2>/dev/null
mount -t bpf bpf /sys/fs/bpf 2>/dev/null
ip link set lo up
hostname vfs-lab
cd /work || exit 1
if [ -s /work/out/cmd ]; then
    bash /work/out/cmd > /work/out/run.log 2>&1
    echo $? > /work/out/status
    dmesg > /work/out/dmesg.log
else
    setsid -c bash -i
fi
sync
echo o > /proc/sysrq-trigger
sleep 10
