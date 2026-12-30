#!/bin/bash
# compare.sh - lab 14, to complete: compare the I/O schedulers on one slow device.
#
#   compare.sh [SECONDS]      length of one run, default 10
# SPDX-License-Identifier: GPL-2.0-only
set -eu
[ "$(hostname)" = vfs-lab ] || { echo "run this in the lab VM only" >&2; exit 2; }
seconds=${1:-10}
modprobe null_blk gb=8 submit_queues=1 poll_queues=0 hw_queue_depth=4 irqmode=2 \
	completion_nsec=2000000 max_sectors=256 rotational=1
trap 'modprobe -r null_blk' EXIT
queue=/sys/block/nullb0/queue

# The load: one synchronous reader, and a direct writer with 64 requests in flight.
load() {
	fio --output-format=json --direct=1 --time_based --runtime="$seconds" \
		--filename=/dev/nullb0 --percentile_list=50:99 \
		--name=reader --rw=randread --bs=4k --ioengine=psync --size=1g \
		--name=writer --rw=write --bs=128k --ioengine=io_uring --iodepth=64 \
		--size=1g --offset=1g
}

cat $queue/scheduler
load > /tmp/result.json
# TODO 1: run the load with each scheduler of the list, three times, interleaved.
# TODO 2: print the p99 of the reader (jobs[0].read.clat_ns.percentile) and the rate of
#         the writer (jobs[1].write.bw_bytes): median and spread.
# TODO 3: while the load runs, read /sys/kernel/debug/block/nullb0/sched/.
# TODO 4: change one tunable. Write your prediction before you run.
