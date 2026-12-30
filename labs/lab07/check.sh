#!/bin/sh
# check.sh - Lab 07: ramblk, ext4 on it, fio verify, flush, power cut, timeout.
# Runs as root in the lab VM, from /work.
# SPDX-License-Identifier: GPL-2.0-only
set -u
dir=labs/lab07 src=src/08-ramblk-kernel
q=/sys/block/ramblk0/queue dbg=/sys/kernel/debug/ramblk0 mnt=/mnt/ramblk
fail=0
ok()   { echo "ok:   $*"; }
bad()  { echo "FAIL: $*"; fail=1; }
t()    { d=$1; shift; if "$@" >/tmp/t.log 2>&1; then ok "$d"; else bad "$d"; cat /tmp/t.log; fi; }
stat() { awk -v k="$1" '$1 == k { print $2 }' $dbg/stats; }
load() { insmod $src/ramblk.ko "$@" || { bad "insmod ramblk $*"; exit 1; }; }
direct() { i=$1; o=$2; n=$3; shift 3; dd if="$i" of="$o" bs=4k count="$n" "$@" status=none; }
mkdir -p $mnt
head -c 1M /dev/urandom > /tmp/pattern

echo "== build"
if make -C $src > /tmp/make.log 2>&1 && ! grep -qE '[.][ch]:[0-9:]+ warning:|WARNING: modpost' /tmp/make.log; then
    ok "ramblk builds without warning"
else
    bad "ramblk build"; cat /tmp/make.log; exit 1
fi

echo "== write-through device: no flush reaches the driver"
load size_mb=128
t "limits: write through, discard and write zeroes supported" \
    sh -c "[ '$(cat $q/write_cache)' = 'write through' ] && [ $(cat $q/discard_max_bytes) -gt 0 ] && [ $(cat $q/write_zeroes_max_bytes) -gt 0 ]"
direct /tmp/pattern /dev/ramblk0 16 oflag=direct conv=fsync
t "fsync() on the device sent no flush" [ "$(stat flush)" = 0 ]
blkdiscard -o 0 -l 32768 /dev/ramblk0
t "a discard reached the driver" [ "$(stat discard)" -ge 1 ]
t "discarded blocks read as zero" sh -c "dd if=/dev/ramblk0 bs=32k count=1 iflag=direct status=none | cmp -n 32768 - /dev/zero"
blkdiscard -z -o 32768 -l 32768 /dev/ramblk0
t "write zeroes reached the driver" [ "$(stat write_zeroes)" -ge 1 ]
rmmod ramblk

echo "== ext4 and fio verify, volatile cache on"
load size_mb=256 wcache=1
t "limits: write back, FUA" sh -c "[ '$(cat $q/write_cache)' = 'write back' ] && [ $(cat $q/fua) = 1 ]"
t "mkfs.ext4" mkfs.ext4 -q /dev/ramblk0
t "mount" mount /dev/ramblk0 $mnt
f0=$(stat flush); u0=$(stat fua)
echo hello > $mnt/a; sync $mnt/a
f1=$(stat flush); u1=$(stat fua)
echo "      one fsync() of a new file: $((f1 - f0)) flush, $((u1 - u0)) FUA write"
t "fsync() reached the device" [ $((f1 - f0)) -ge 1 ]
t "fio: write then verify, io_uring, direct" fio --name=verify --directory=$mnt --size=64M \
    --rw=randwrite --bsrange=4k-128k --ioengine=io_uring --iodepth=16 --direct=1 \
    --verify=crc32c --do_verify=1 --verify_fatal=1 --numjobs=2 --group_reporting
t "fio: buffered writes and fsync, then verify" fio --name=buffered --directory=$mnt --size=32M \
    --rw=randwrite --bs=4k --fsync=64 --verify=crc32c --verify_fatal=1
echo "      doorbells $(stat doorbell) for $(($(stat read) + $(stat write))) requests, commit_rqs $(stat commit_rqs)"
t "umount" umount $mnt
t "e2fsck finds no error" e2fsck -fn /dev/ramblk0

echo "== power cut on the raw device"
sync_dirty() { blockdev --flushbufs /dev/ramblk0; direct /dev/zero /dev/ramblk0 1 oflag=direct conv=fsync; }
sync_dirty
direct /tmp/pattern /dev/ramblk0 16 oflag=direct seek=1000
t "written data is dirty in the cache" [ "$(stat sectors_dirty)" = 128 ]
echo 0 > $dbg/power
t "the cache content was lost" [ "$(stat sectors_lost)" = 128 ]
t "I/O fails without power" sh -c '! dd if=/dev/ramblk0 of=/dev/null bs=4k count=1 iflag=direct 2>/dev/null'
echo 1 > $dbg/power
t "unflushed write: lost" sh -c '! dd if=/dev/ramblk0 bs=4k skip=1000 count=16 iflag=direct status=none | cmp -s -n 65536 - /tmp/pattern'
direct /tmp/pattern /dev/ramblk0 16 oflag=direct,dsync seek=1000
echo 0 > $dbg/power; echo 1 > $dbg/power
t "O_DSYNC write (FUA): kept" sh -c 'dd if=/dev/ramblk0 bs=4k skip=1000 count=16 iflag=direct status=none | cmp -n 65536 - /tmp/pattern'
direct /tmp/pattern /dev/ramblk0 16 oflag=direct conv=fsync seek=2000
echo 0 > $dbg/power; echo 1 > $dbg/power
t "write then fsync() (flush): kept" sh -c 'dd if=/dev/ramblk0 bs=4k skip=2000 count=16 iflag=direct status=none | cmp -n 65536 - /tmp/pattern'

echo "== power cut under ext4"
sh $dir/solution/crash.sh > /tmp/crash.log 2>&1; sed 's/^/      /' /tmp/crash.log
t "the synced file survived" grep -qx 'synced: kept' /tmp/crash.log
t "the unsynced file did not" grep -qx 'unsynced: lost' /tmp/crash.log
t "the filesystem is consistent" grep -qx 'e2fsck: clean' /tmp/crash.log
rmmod ramblk

echo "== without FUA, the block layer adds a flush after the write"
load size_mb=64 wcache=1 fua=0
f0=$(stat flush)
direct /tmp/pattern /dev/ramblk0 1 oflag=direct,dsync
t "O_DSYNC write: one flush, no FUA" [ "$(stat fua)" = 0 -a $(($(stat flush) - f0)) = 1 ]
rmmod ramblk

echo "== few tags and a scheduler: ->commit_rqs() rings the doorbell"
load size_mb=64 hw_queues=1 queue_depth=4 latency_us=200 timeout_ms=10000
echo mq-deadline > $q/scheduler
t "fio, queue depth 64 on 4 tags" fio --name=tags --filename=/dev/ramblk0 --rw=randread --bs=4k \
    --ioengine=io_uring --iodepth=64 --iodepth_batch=32 --direct=1 --size=32M
echo "      commit_rqs $(stat commit_rqs), timeout $(stat timeout)"
t "commit_rqs was used, nothing timed out" [ "$(stat commit_rqs)" -ge 1 -a "$(stat timeout)" = 0 ]
rmmod ramblk

echo "== latency and timeout"
load size_mb=64 timeout_ms=1000 hw_queues=1 latency_us=2000
s=$(date +%s%N); direct /dev/ramblk0 /dev/null 50 iflag=direct; e=$(date +%s%N)
echo "      50 reads with 2 ms of latency: $(((e - s) / 1000000)) ms"
t "latency_us delays each completion" [ $(((e - s) / 1000000)) -ge 100 ]
echo 0 > /sys/module/ramblk/parameters/latency_us
echo 1 > $dbg/drop
s=$(date +%s%N); dd if=/dev/ramblk0 of=/dev/null bs=4k count=1 iflag=direct 2>/tmp/dd.log; rc=$?; e=$(date +%s%N)
sed -n 1p /tmp/dd.log | sed 's/^/      /'
echo "      after $(((e - s) / 1000000)) ms"
t "a lost command ends in ETIMEDOUT" [ $rc -ne 0 -a "$(stat timeout)" = 1 ]
t "the next read works" direct /dev/ramblk0 /dev/null 1 iflag=direct
rmmod ramblk

t "module unloaded" sh -c '! grep -qw ramblk /proc/modules'
[ $fail = 0 ] && echo "lab07: PASS" || echo "lab07: FAIL"
exit $fail
