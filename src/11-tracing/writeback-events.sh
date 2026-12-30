#!/bin/sh
# writeback-events.sh - record what happens between write(), fsync() and the device.
#
#   writeback-events.sh [-n] FILE [KIB]
#
#   -n   no fsync(): let the flusher write the data after dirty_expire_centisecs
#
# Teaches: trace-cmd with several event systems, and the order of the events:
# dirty the folio, start writeback, submit data, commit the journal, flush the device.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
sync=1
[ "${1:-}" = -n ] && { sync=0; shift; }
[ $# -ge 1 ] || { echo "usage: $0 [-n] FILE [KIB]" >&2; exit 2; }
file=$1; kib=${2:-64}
dat=$(mktemp /tmp/wb-XXXXXX.dat)
trap 'rm -f "$dat" "$dat".cpu*' EXIT INT TERM

if [ $sync = 1 ]; then
	work="import os,sys
fd=os.open(sys.argv[1],os.O_CREAT|os.O_WRONLY,0o644)
os.write(fd,b'x'*(int(sys.argv[2])*1024))
os.fsync(fd)"
else
	expire=$(cat /proc/sys/vm/dirty_expire_centisecs)
	period=$(cat /proc/sys/vm/dirty_writeback_centisecs)
	work="import os,sys,time
fd=os.open(sys.argv[1],os.O_CREAT|os.O_WRONLY,0o644)
os.write(fd,b'x'*(int(sys.argv[2])*1024))
time.sleep(($expire+2*$period)/100+1)"
fi
journal=""
[ -d /sys/kernel/tracing/events/jbd2 ] && journal="-e jbd2:jbd2_start_commit -e jbd2:jbd2_end_commit"
# shellcheck disable=SC2086
trace-cmd record -q -o "$dat" \
	-e writeback:writeback_dirty_folio \
	-e writeback:writeback_start -e writeback:writeback_written \
	-e writeback:writeback_single_inode \
	-e block:block_bio_queue -e block:block_rq_issue -e block:block_rq_complete \
	$journal \
	python3 -c "$work" "$file" "$kib" >/dev/null
# Keep the events of the device of FILE; writeback prints it as "8:0", block as "8,0".
dev=$(stat -c '%Hd[:,]%Ld' "$file")
trace-cmd report -i "$dat" 2>/dev/null | grep -E "(bdi|dev|:) +$dev"
