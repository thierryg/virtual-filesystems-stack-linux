#!/bin/sh
# check.sh - Lab 05: build, load, and mount emptyfs. Runs as root in the lab VM, from /work.
# SPDX-License-Identifier: GPL-2.0-only
set -u
dir=labs/lab05
fail=0
ok()  { echo "ok:   $*"; }
bad() { echo "FAIL: $*"; fail=1; }
t()   { d=$1; shift; if "$@" >/dev/null 2>&1; then ok "$d"; else bad "$d"; fi; }
nt()  { d=$1; shift; if "$@" >/dev/null 2>&1; then bad "$d"; else ok "$d"; fi; }

for d in start solution; do
    if make -C $dir/$d > /tmp/make.log 2>&1 && ! grep -qE '[.][ch]:[0-9:]+ warning:|WARNING: modpost' /tmp/make.log; then
        ok "$d builds without warning"
    else
        bad "$d builds without warning"; cat /tmp/make.log
    fi
done

mnt=/mnt/empty; mkdir -p $mnt
insmod $dir/start/emptyfs.ko
nt "start: loaded, but not in /proc/filesystems" grep -qw emptyfs /proc/filesystems
rmmod emptyfs

nt "before: emptyfs is not in /proc/filesystems" grep -qw emptyfs /proc/filesystems
insmod $dir/solution/emptyfs.ko || { bad "insmod"; exit 1; }
t  "after: /proc/filesystems has 'nodev emptyfs'" grep -Pqx 'nodev\temptyfs' /proc/filesystems
t  "the module carries the alias fs-emptyfs" sh -c "modinfo -F alias $dir/solution/emptyfs.ko | grep -qx fs-emptyfs"

t  "mount" mount -t emptyfs none $mnt
echo "--- what the user sees"
grep emptyfs /proc/filesystems /proc/mounts
ls -la $mnt; stat -f -c 'type 0x%t, block size %S' $mnt
echo "---"
t  "statfs() reports the magic number" [ "$(stat -f -c %t $mnt)" = 454d5054 ]
t  "the directory is empty" [ -z "$(ls -A $mnt)" ]
nt "create fails: there is no ->create" touch $mnt/file
touch $mnt/file 2>&1 | sed 's/^/      /'
nt "mkdir fails: there is no ->mkdir" mkdir $mnt/dir
mkdir $mnt/dir 2>&1 | sed 's/^/      /'
nt "the module is pinned while mounted" rmmod emptyfs
t  "umount" umount $mnt

t  "mount with mode=700" mount -t emptyfs -o mode=700 none $mnt
t  "the option reached the inode" [ "$(stat -c %a $mnt)" = 700 ]
t  "show_options reports it" grep -q ' emptyfs .*mode=700' /proc/mounts
mkdir -p /mnt/empty2; mount -t emptyfs none /mnt/empty2
t  "each mount has its own superblock" [ "$(stat -c %d $mnt)" != "$(stat -c %d /mnt/empty2)" ]
umount /mnt/empty2 $mnt
nt "an unknown option is refused" mount -t emptyfs -o color=red none $mnt
nt "mode=1777 is refused" mount -t emptyfs -o mode=1777 none $mnt

t  "rmmod" rmmod emptyfs
nt "gone from /proc/filesystems" grep -qw emptyfs /proc/filesystems
[ $fail = 0 ] && echo "lab05: PASS" || echo "lab05: FAIL"
exit $fail
