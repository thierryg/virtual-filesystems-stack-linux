#!/bin/sh
# check.sh - verify lab 08: driver messages, superblock reuse, and propagation.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")/../.."
make -s -C src/09-mount-api
PATH=$PATH:$PWD/src/09-mount-api
fail() { echo "FAIL: $*"; exit 1; }
# refused MESSAGE COMMAND...: the command must fail and print MESSAGE
refused() {
    want=$1; shift
    if out=$("$@" 2>&1); then fail "'$*' succeeded"; fi
    echo "$out" | grep -q "$want" || fail "'$*' did not print '$want': $out"
    echo "ok: $* -> $want"
}

mkfs.ext4 -q -F /dev/vda
mkdir -p /mnt/a /mnt/b
newmount -v -t ext4 /dev/vda /mnt/a
refused 'colour' newmount -t ext4 -o colour=red /dev/vda /mnt/b
refused 'data' newmount -t ext4 -o data=fast /dev/vda /mnt/b
refused 'reusing existing filesystem not allowed' newmount -t ext4 -x /dev/vda /mnt/b
refused "Can't lookup blockdev" newmount -t ext4 /dev/vdz /mnt/b
newmount -n -t ext4 /dev/vda /mnt/b
if grep -q ' /mnt/b ' /proc/self/mounts; then fail 'a detached mount is visible'; fi
echo 'ok: a detached mount is not visible'

newmount -t ext4 -a ro /dev/vda /mnt/b
touch /mnt/a/file
if touch /mnt/b/file 2>/dev/null; then fail 'the read-only view accepts a write'; fi
grep -q ' /mnt/b ext4 ro,' /proc/self/mounts || fail '/mnt/b is not ro in mounts'
grep -q ' /mnt/b ro,.* - ext4 /dev/vda rw' /proc/self/mountinfo || fail 'the superblock is not rw'
[ "$(grep ' - ext4 /dev/vda ' /proc/self/mountinfo | cut -d' ' -f3 | sort -u | wc -l)" = 1 ] ||
    fail 'the two mounts do not share a superblock'
echo 'ok: one superblock, a writable mount and a read-only mount'
umount /mnt/a /mnt/b

out=$(sh labs/lab08/solution/propagation.sh)
echo "$out"
[ "$out" = 'shared: host-to-child=yes child-to-host=yes
slave: host-to-child=yes child-to-host=no
private: host-to-child=no child-to-host=no' ] || fail 'unexpected propagation'
echo 'PASS lab08'
