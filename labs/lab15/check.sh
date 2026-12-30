#!/bin/sh
# check.sh - lab 15: the trace alone names the right layer in each of the four cases.
# SPDX-License-Identifier: GPL-2.0-only
cd "$(dirname "$0")" || exit 1
n=0 failed=0
ok() { # ok TEXT COMMAND...
	text=$1; shift; n=$((n + 1))
	if "$@" > /tmp/check.out 2>&1; then echo "ok $n - $text"
	else echo "FAIL $n - $text"; sed 's/^/    /' /tmp/check.out; failed=1; fi
}
S=${LAB_DIR:-solution}
# average of the last second that the application printed, in ms
average() { tail -n 1 /tmp/app.log | awk '{ print $4 }'; }
# shellcheck disable=SC2329  # called through ok()
below() { awk -v a="$(average)" -v b="$1" 'BEGIN { print a, b; exit !(a != "" && a + 0 < b) }'; }
fix() {
	case $1 in
	1) sz=$(blockdev --getsz /dev/sda)
	   dmsetup suspend vault; echo "0 $sz linear /dev/sda 0" | dmsetup load vault; dmsetup resume vault ;;
	2) echo "$(cat /sys/block/vda/dev) riops=max" > /sys/fs/cgroup/lab15/io.max ;;
	3) pkill -x fio ;;
	esac
}
expect() {
	case $1 in
	1) echo "stacked device" ;; 2) echo "above the block layer" ;;
	3) echo "block queue" ;; 4) echo "device " ;;
	esac
}

for c in 1 2 3 4; do
	bash start/setup.sh start $c; sleep 2
	echo "--- case $c, the application sees:"; tail -n 1 /tmp/app.log
	python3 "$S/diagnose.py" 4 > /tmp/verdict 2>&1; cat /tmp/verdict
	ok "case $c: the layer is found" grep -q "^verdict: $(expect $c)" /tmp/verdict
	before=$(average)
	[ $c = 4 ] || { fix $c; sleep 2.5
		ok "case $c: one change removes the delay" below "$(awk -v b="$before" 'BEGIN { print b / 2 }')"; }
done
timeout 20 bpftrace -e "$(cat "$S/rqtime.bt") interval:s:2 { exit(); }" > /tmp/rqtime 2>&1
ok "rqtime.bt prints the device histogram" grep -q '@device_us' /tmp/rqtime
bash start/setup.sh stop
ok "the cleanup is complete" sh -c '! test -e /dev/lab15 && ! lsmod | grep -q null_blk'
exit $failed
