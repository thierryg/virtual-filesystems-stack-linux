#!/bin/bash
# setup.sh - lab 15: prepare a system with a hidden problem. Do not read below: solve it.
#
#   setup.sh start CASE      CASE is 1, 2, 3, or 4; starts the application
#   setup.sh stop            remove everything
#
# The application reads /dev/lab15. Its output is in /tmp/app.log.
# SPDX-License-Identifier: GPL-2.0-only






























set -eu
[ "$(hostname)" = vfs-lab ] || { echo "run this in the lab VM only" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
G=/sys/fs/cgroup/lab15

stop() {
	pkill -f "$here/app.py" 2>/dev/null || true
	pkill -x fio 2>/dev/null || true
	sleep 0.3
	rm -f /dev/lab15
	dmsetup remove --retry vault 2>/dev/null || true
	modprobe -r null_blk 2>/dev/null || true
	[ ! -d $G ] || rmdir $G
}
model() { modprobe null_blk gb=4 submit_queues=1 poll_queues=0 irqmode=2 "$@"; echo none > /sys/block/nullb0/queue/scheduler; }

case ${1:-} in
start)
	stop
	mkdir -p $G
	case ${2:-} in
	1)	dmsetup create vault --table "0 $(blockdev --getsz /dev/sda) delay /dev/sda 0 20 /dev/sda 0 0"
		dmsetup mknodes
		ln -s /dev/mapper/vault /dev/lab15 ;;
	2)	echo +io > /sys/fs/cgroup/cgroup.subtree_control
		echo "$(cat /sys/block/vda/dev) riops=50" > $G/io.max
		ln -s /dev/vda /dev/lab15 ;;
	3)	model hw_queue_depth=4 completion_nsec=1000000
		ln -s /dev/nullb0 /dev/lab15
		fio --name=load --filename=/dev/nullb0 --offset=2g --rw=randwrite --bs=4k --direct=1 \
			--ioengine=psync --numjobs=48 --thread --time_based --runtime=3600 \
			--output=/dev/null > /dev/null 2>&1 & ;;
	4)	model hw_queue_depth=64 completion_nsec=20000000
		ln -s /dev/nullb0 /dev/lab15 ;;
	*)	echo "case 1 to 4" >&2; exit 2 ;;
	esac
	sh -c "echo \$\$ > $G/cgroup.procs; exec python3 $here/app.py /dev/lab15" > /tmp/app.log 2>&1 & ;;
stop) stop ;;
*) sed -n '2,8s/^# \{0,1\}//p' "$0"; exit 2 ;;
esac
