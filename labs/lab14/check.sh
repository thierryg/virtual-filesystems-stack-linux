#!/bin/sh
# check.sh - lab 14: the comparison runs for every scheduler, and the facts of the module hold.
# SPDX-License-Identifier: GPL-2.0-only
cd "$(dirname "$0")" || exit 1
n=0 failed=0
ok() { # ok TEXT COMMAND...
	text=$1; shift; n=$((n + 1))
	if "$@" > /tmp/check.out 2>&1; then echo "ok $n - $text"
	else echo "FAIL $n - $text"; sed 's/^/    /' /tmp/check.out; failed=1; fi
}
# shellcheck disable=SC2329  # called through ok()
not() { ! "$@"; }
# shellcheck disable=SC2329  # called through ok()
put() { echo "$1" > "$Q/$2"; }
Q=/sys/block/nullb0/queue D=/sys/kernel/debug/block/nullb0
# shellcheck disable=SC2329  # called through ok()
writes_wait() { # one look can fall between two dispatches: try for a second
	for _ in $(seq 20); do
		[ "$(wc -l < "$D/sched/write1_fifo_list")" -lt 2 ] || return 0
		sleep 0.05
	done
	return 1
}
p99() { awk -v s="$1" '$1 == s { print $3 }' /tmp/lab14.txt; }
# shellcheck disable=SC2329  # called through ok()
less() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a != "" && b != "" && a + 0 < b + 0) }'; }

python3 "${LAB_DIR:-solution}/compare.py" --seconds "${SECS:-3}" --repeat 1 > /tmp/lab14.txt 2>&1
ok "the comparison runs" test $? -eq 0
cat /tmp/lab14.txt
for s in none mq-deadline kyber bfq; do ok "a p99 for $s" test -n "$(p99 $s)"; done
ok "the result names a scheduler and its p99" grep -q '^Lowest reader p99: .* ms' /tmp/lab14.txt
before=$(p99 mq-deadline)
python3 "${LAB_DIR:-solution}/compare.py" --seconds "${SECS:-3}" --repeat 1 \
	--set mq-deadline:async_depth=2 > /tmp/lab14.txt 2>&1
grep '^mq-deadline' /tmp/lab14.txt
ok "mq-deadline: async_depth=2 keeps tags for the reader and lowers its p99" \
	less "$(p99 mq-deadline)" "$before"

modprobe null_blk gb=1 submit_queues=1 poll_queues=0 hw_queue_depth=4 irqmode=2 completion_nsec=2000000
ok "one hardware queue: the default is mq-deadline" grep -q '\[mq-deadline\]' $Q/scheduler
ok "async_depth equals nr_requests" cmp $Q/async_depth $Q/nr_requests
put 1 iosched/fifo_batch; put bfq scheduler; put mq-deadline scheduler
ok "a switch resets the tunables" grep -qx 16 $Q/iosched/fifo_batch
fio --name=w --filename=/dev/nullb0 --rw=randwrite --direct=1 --ioengine=io_uring \
	--iodepth=64 --time_based --runtime=3 --output=/dev/null &
sleep 1.5
ok "debugfs lists the writes that wait in the scheduler" writes_wait
wait
put none scheduler
ok "async_depth cannot change without a scheduler" not put 2 async_depth
ok "none has no tunables" not test -e $Q/iosched
modprobe -r null_blk
modprobe null_blk gb=1 submit_queues=4
ok "several hardware queues: the default is none" grep -q '\[none\]' $Q/scheduler
modprobe -r null_blk
exit $failed
