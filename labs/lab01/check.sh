#!/bin/sh
# check.sh - Lab 01: one read(), traced cold and warm. Runs as root in the lab VM, from /work.
# SPDX-License-Identifier: BSD-3-Clause
set -u
dir=labs/lab01; mnt=/mnt/lab01; out=/tmp/lab01; fail=0
mkdir -p $out
ok()  { echo "ok:   $*"; }
bad() { echo "FAIL: $*"; fail=1; }
t()   { d=$1; shift; if "$@" >/dev/null 2>&1; then ok "$d"; else bad "$d"; fi; }
nt()  { d=$1; shift; if "$@" >/dev/null 2>&1; then bad "$d"; else ok "$d"; fi; }

t "start: ext4 on /dev/vda with a 1 MiB file" sh $dir/start/prepare.sh $mnt
nt "start: the layer table is still to fill in" python3 $dir/start/annotate.py $dir/start/layers.tsv /dev/null

sh src/11-tracing/read-graph.sh -c $mnt/data > $out/cold.txt || bad "cold trace"
sh src/11-tracing/read-graph.sh $mnt/data > $out/warm.txt || bad "warm trace"
echo "functions called: cold $(grep -c '();\|() {' $out/cold.txt), warm $(grep -c '();\|() {' $out/warm.txt)"

for f in vfs_read ext4_file_read_iter filemap_read page_cache_sync_ra ext4_readahead submit_bio; do
	t "cold read calls $f" grep -qw "$f" $out/cold.txt
done
t "cold read reaches the virtio driver" grep -qE 'virtio_queue_rqs?' $out/cold.txt
t "warm read calls filemap_read" grep -qw filemap_read $out/warm.txt
nt "warm read calls no readahead" grep -qw page_cache_sync_ra $out/warm.txt
nt "warm read submits no bio" grep -qw submit_bio $out/warm.txt

echo "--- layers of the cold read"
python3 $dir/solution/annotate.py $dir/solution/layers.tsv $out/cold.txt | tee $out/annotated.txt
order=$(python3 $dir/solution/annotate.py --summary $dir/solution/layers.tsv $out/cold.txt)
echo "--- $order"
t "layers are entered in the order vfs, fs, cache, block, driver" \
	[ "$order" = "vfs > fs > cache > block > driver" ]
t "the tracer is off again" grep -qx nop /sys/kernel/tracing/current_tracer
umount $mnt
if [ $fail = 0 ]; then echo "lab01: PASS"; else echo "lab01: FAIL"; fi
exit $fail
