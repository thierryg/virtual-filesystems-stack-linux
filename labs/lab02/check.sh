#!/bin/sh
# check.sh - Lab 02: life of an unlinked open file. Runs as root in the lab VM, from /work.
# SPDX-License-Identifier: BSD-3-Clause
set -u
dir=labs/lab02; mnt=/mnt/lab02; out=/tmp/lab02; fail=0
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

echo "--- holder"
$dir/solution/holder $mnt > $out/run.txt || bad "holder"
cat $out/run.txt
free() { sed -n "s/^$1 *free *\([0-9]*\) MiB.*/\1/p" $out/run.txt; }
w=$(free written); u=$(free 'after unlink()'); c=$(free 'after close() of one fd'); l=$(free 'after the last close()')
t "unlink() frees nothing while the file is open" [ "$w" = "$u" ]
t "closing one of two descriptors frees nothing" [ "$u" = "$c" ]
t "the last close() frees the 64 MiB" [ $((l - c)) -ge 63 ]
t "st_nlink is 0 after unlink()" grep -q 'after unlink().*st_nlink 0' $out/run.txt

mkfifo $out/go
$dir/solution/holder $mnt pause < $out/go > $out/held.txt &
exec 9> $out/go
for _ in $(seq 100); do grep -q holds $out/held.txt && break; sleep 0.1; done
pid=$(sed -n 's/^pid \([0-9]*\) .*/\1/p' $out/held.txt); fd=$(sed -n 's/.*holds fd //p' $out/held.txt)
echo "--- $(readlink /proc/"$pid"/fd/"$fd")"
t "/proc shows the file as deleted" sh -c "readlink /proc/$pid/fd/$fd | grep -q '(deleted)'"
t "the content can be copied from /proc/PID/fd" cp /proc/"$pid"/fd/"$fd" $out/saved
t "the copy is complete" [ "$(stat -c %s $out/saved)" = 67108864 ]
rm -f $out/saved
nt "umount is refused while the file is open" umount $mnt
bpftrace $dir/solution/lifetime.bt holder > $out/trace.txt 2>&1 &
bt=$!
for _ in $(seq 150); do grep -q 'Attach' $out/trace.txt && break; sleep 0.2; done
sleep 1
echo go >&9; exec 9>&-
# shellcheck disable=SC2329  # called through t()
wait_gone() { for _ in $(seq 100); do [ -d /proc/"$1" ] || return 0; sleep 0.1; done; return 1; }
t "holder ends" wait_gone "$pid"
sleep 1; kill -INT $bt; wait $bt
echo "--- last close()"; grep -v -i attach $out/trace.txt
t "the last close() evicts the inode" grep -q 'evict .*i_nlink 0, 64 MiB' $out/trace.txt
t "ext4 truncates it to free the blocks" grep -q ext4_truncate $out/trace.txt
t "umount works now" umount $mnt
if [ $fail = 0 ]; then echo "lab02: PASS"; else echo "lab02: FAIL"; fi
exit $fail
