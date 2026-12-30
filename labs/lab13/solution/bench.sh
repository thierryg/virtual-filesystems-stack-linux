#!/bin/bash
# bench.sh - lab 13: five optimizations, one at a time, each with a before and an after.
#
#   bench.sh [all | writes | group | prealloc | readahead | dirty]
#
# Each step prints two or three lines: CASE NAME, time, and the counters that explain
# the time. Counters do not depend on the load of the machine; times do. RUNS repeats
# every case (default 3); the median time and the spread are printed.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
[ "$(hostname)" = vfs-lab ] || { echo "run this in the lab VM only" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
RUNS=${RUNS:-3}
DEV=${DEV:-/dev/nvme0n1} M=/mnt/lab13 BIN=/tmp/reclog
name=$(basename "$DEV")

setup() {
	gcc -Wall -Wextra -O2 -o "$BIN" "$here/reclog.c"
	# No background initialization: it would add writes to the counters.
	mkfs.ext4 -q -F -E lazy_itable_init=0,lazy_journal_init=0 "$DEV"
	mkdir -p "$M"; mount "$DEV" "$M"
}
cleanup() {
	umount "$M" 2>/dev/null || true
	dmsetup remove lab13 2>/dev/null || true
	modprobe -r null_blk 2>/dev/null || true
}
trap cleanup EXIT

stat_field() { awk -v n="$1" '{ print $n }' "/sys/block/$name/stat"; }
now() { date +%s%N; }

# run CASE COMMAND...: median time of RUNS runs, then writes, flushes, and KiB per run
run() {
	local label=$1 t w f k times=""; shift
	sync
	w=$(stat_field 5) k=$(stat_field 7) f=$(stat_field 16)
	for _ in $(seq "$RUNS"); do
		t=$(now); "$@"; times="$times $((($(now) - t) / 1000))"
	done
	# shellcheck disable=SC2086
	printf '%s\n' $times | sort -n | awk -v label="$label" -v runs="$RUNS" \
		-v w=$(($(stat_field 5) - w)) -v f=$(($(stat_field 16) - f)) \
		-v k=$((($(stat_field 7) - k) / 2)) '
		{ t[NR] = $1 }
		END { m = t[int((NR + 1) / 2)]
		      printf "%-22s %9.1f ms +/-%3.0f%%  %6d writes %6d flushes %7d KiB\n",
			label, m / 1000, 100 * (t[NR] - t[1]) / m, w / runs, f / runs, k / runs }'
}

writes() {
	echo "# 1. Larger writes: 100000 records, no fdatasync() before the end"
	for size in 128 65536; do
		run "write-$size" "$BIN" -n -b $size "$M/log" 100000
		strace -f -c -o /tmp/calls "$BIN" -n -b $size "$M/log" 100000
		awk -v s=$size '$NF == "write" { print "  system calls, write-" s ": " $4 }' /tmp/calls
	done
}

group() {
	echo "# 2. Group commit: 512 records, all safe at the end"
	for g in 1 8 64; do run "group-$g" "$BIN" -b 8192 -g $g "$M/log" 512; done
}

prealloc() {
	echo "# 3. Preallocation: 512 records, 8 for each fdatasync()"
	run "append" "$BIN" -b 1024 -g 8 "$M/log" 512
	run "fallocate" "$BIN" -b 1024 -g 8 -p "$M/log" 512
	run "zero-filled" "$BIN" -b 1024 -g 8 -z "$M/log" 512
	filefrag "$M/log" | sed 's/^/  /'
}

readahead() {
	echo "# 4. Readahead: scan 64 MiB behind a delay of 2 ms for each read"
	dd if=/dev/zero of="$M/scan" bs=1M count=64 status=none
	umount "$M"
	dmsetup create lab13 --table "0 $(blockdev --getsz "$DEV") delay $DEV 0 2 $DEV 0 0"
	dmsetup mknodes			# the lab VM has no udev
	mount -o ro /dev/mapper/lab13 "$M"
	local dm t r; dm=$(dmsetup info -c --noheadings -o blkdevname lab13)
	for kb in 16 128 1024; do
		echo $kb > "/sys/block/$dm/queue/read_ahead_kb"
		echo 3 > /proc/sys/vm/drop_caches
		r=$(stat_field 1) t=$(now)
		dd if="$M/scan" of=/dev/null bs=16k status=none
		printf 'readahead-%-12s %9.1f ms %22d reads\n' $kb \
			$((($(now) - t) / 1000000)).0 $(($(stat_field 1) - r))
	done
	umount "$M"; dmsetup remove lab13; mount "$DEV" "$M"
}

dirty_kib() { awk '/^(Dirty|Writeback):/ { s += $2 } END { print s }' /proc/meminfo; }

dirty() {
	echo "# 5. Dirty limits: write 256 MiB to a device of 100 MB/s, then fsync()"
	modprobe null_blk gb=1 submit_queues=1 poll_queues=0 hw_queue_depth=8 irqmode=2 completion_nsec=100000 mbps=100
	local old_bg old t max pid
	exec 9< /dev/nullb0		# the last close of a block device writes its cache
	old_bg=$(cat /proc/sys/vm/dirty_background_ratio) old=$(cat /proc/sys/vm/dirty_ratio)
	for case in ratio bytes; do
		if [ $case = bytes ]; then
			echo $((8 << 20)) > /proc/sys/vm/dirty_background_bytes
			echo $((32 << 20)) > /proc/sys/vm/dirty_bytes
		fi
		dd if=/dev/zero of=/dev/nullb0 bs=1M count=256 status=none & pid=$!
		max=0
		while kill -0 $pid 2>/dev/null; do
			t=$(dirty_kib); [ "$t" -le "$max" ] || max=$t
			sleep 0.05
		done
		wait $pid
		# a fast writer can end between two samples: its data is still dirty here
		t=$(dirty_kib); [ "$t" -le "$max" ] || max=$t
		t=$(now); blockdev --flushbufs /dev/nullb0
		printf 'dirty-%-16s %9d ms to sync %9d KiB dirty at most\n' $case \
			$((($(now) - t) / 1000000)) "$max"
	done
	echo "$old_bg" > /proc/sys/vm/dirty_background_ratio
	echo "$old" > /proc/sys/vm/dirty_ratio
	exec 9<&-
	modprobe -r null_blk
}

setup
case ${1:-all} in
all) writes; group; prealloc; readahead; dirty ;;
writes | group | prealloc | readahead | dirty) "$1" ;;
*) sed -n '2,9s/^# \{0,1\}//p' "$0"; exit 2 ;;
esac
