#!/bin/sh
# check.sh - Lab 03: cost of cold, warm, and negative lookups. Runs as root in the lab VM.
# SPDX-License-Identifier: BSD-3-Clause
set -u
dir=labs/lab03; mnt=/mnt/lab03; out=/tmp/lab03; fail=0
mkdir -p $mnt $out
ok()  { echo "ok:   $*"; }
bad() { echo "FAIL: $*"; fail=1; }
t()   { d=$1; shift; if "$@" >/dev/null 2>&1; then ok "$d"; else bad "$d"; fi; }

for d in start solution; do
	if make -C $dir/$d > $out/make.log 2>&1 && ! grep -qi 'warning:' $out/make.log; then
		ok "$d builds without warning"
	else
		bad "$d builds without warning"; cat $out/make.log
	fi
done
mkfs.ext4 -q -F /dev/vda; mount /dev/vda $mnt || exit 1

negatives() { awk '{ print $5 }' /proc/sys/fs/dentry-state; }
before=$(negatives)
$dir/solution/lookup $mnt > $out/run.txt || bad "lookup"
after=$(negatives)
echo "--- $(uname -r)"; cat $out/run.txt
median() { sed -n "s/^$1 *\([0-9]*\) *[0-9]*$/\1/p" $out/run.txt; }
cold=$(median 'cold, file exists'); warm=$(median 'warm, file exists')
miss=$(median 'first miss, no such file'); neg=$(median 'negative dentry')
t "a cold lookup is slower than a warm one" [ "$cold" -gt "$warm" ]
t "a first miss is slower than a negative dentry" [ "$miss" -gt "$neg" ]
# The program drops the caches first, so the count starts again from almost zero.
echo "negative dentries in the cache: $before before the run, $after after"
t "the 1000 missing names are negative dentries now" [ "$after" -ge 900 ]

echo "--- lookups of a second run"
bpftrace src/11-tracing/dcache-lookups.bt -c "$dir/solution/lookup $mnt" lookup > $out/trace.txt 2>&1 \
	|| { bad "bpftrace"; cat $out/trace.txt; }
grep '@lookups' $out/trace.txt
count() { sed -n "s/^@lookups\[$1\]: //p" $out/trace.txt; }
t "warm and negative lookups stay in RCU mode" [ "$(count 'rcu hit')" -ge 2000 ]
t "cold lookups and first misses allocate a dentry" [ "$(count 'new dentry')" -ge 2000 ]
umount $mnt
if [ $fail = 0 ]; then echo "lab03: PASS"; else echo "lab03: FAIL"; fi
exit $fail
