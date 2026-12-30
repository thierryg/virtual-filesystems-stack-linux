#!/bin/sh
# check.sh - Lab 04: dirty pages, writeback, and fsync(). Runs as root in the lab VM.
# SPDX-License-Identifier: BSD-3-Clause
set -u
dir=labs/lab04; mnt=/mnt/lab04; out=/tmp/lab04; fail=0
mkdir -p $mnt $out
ok()  { echo "ok:   $*"; }
bad() { echo "FAIL: $*"; fail=1; }
t()   { d=$1; shift; if "$@" >/dev/null 2>&1; then ok "$d"; else bad "$d"; fi; }
nt()  { d=$1; shift; if "$@" >/dev/null 2>&1; then bad "$d"; else ok "$d"; fi; }

for d in start solution; do
	if make -C $dir/$d > $out/make.log 2>&1 && ! grep -qi 'warning:' $out/make.log; then
		ok "$d builds without warning"
	else
		bad "$d builds without warning"; cat $out/make.log
	fi
done
mkfs.ext4 -q -F /dev/vda; mount /dev/vda $mnt || exit 1

echo "--- a 768 MiB write with a 32 MiB background threshold and a 96 MiB limit"
sh $dir/solution/dirty-run.sh $mnt/big $out/dirty.csv
python3 $dir/solution/plot.py $out/dirty.csv | head -n 24
peak=$(awk -F, 'NR > 1 { s = ($2 + $3) / 1024; if (s > m) m = s } END { print int(m) }' $out/dirty.csv)
echo "peak of dirty + writeback: $peak MiB"
t "pages were dirty" [ "$peak" -ge 16 ]
t "the writer was held near the limit of 96 MiB" [ "$peak" -le 128 ]
t "the limits are restored" [ "$(cat /proc/sys/vm/dirty_ratio)" -gt 0 ]
rm $mnt/big; sync

echo "--- write 64 KiB, then fsync()"
sh src/11-tracing/writeback-events.sh $mnt/small 64 > $out/events.txt || bad "trace-cmd"
grep -v writeback_dirty_folio $out/events.txt | cut -c1-150 | head -n 30
t "folios became dirty" grep -q writeback_dirty_folio $out/events.txt
t "data was written" grep -qE 'block_rq_issue.* WS? ' $out/events.txt
t "a device cache flush was sent" grep -qE 'block_rq_issue: .* (F[A-Z]*|W[A-Z]*F[A-Z]*) ' $out/events.txt

echo "--- durable replace"
echo old > $mnt/conf
strace -e trace=openat,write,fsync,rename,renameat,renameat2 -o $out/strace.txt \
	$dir/solution/durable $mnt conf new || bad "durable"
grep -v '/etc/\|/lib' $out/strace.txt
t "the content was replaced" [ "$(cat $mnt/conf)" = new ]
order=$(sed -n 's/^\(write\|fsync\|rename\)[a-z0-9]*(.*/\1/p' $out/strace.txt | tr '\n' ' ')
t "order is write, fsync, rename, fsync" [ "$order" = "write fsync rename fsync " ]
strace -e trace=fsync -o $out/strace0.txt $dir/start/durable $mnt conf newer
nt "start: the naive version never calls fsync()" grep -q fsync $out/strace0.txt
umount $mnt
if [ $fail = 0 ]; then echo "lab04: PASS"; else echo "lab04: FAIL"; fi
exit $fail
