#!/bin/sh
# trigger.sh DIR - load DIR/memofs.ko, use it as an application would, print the kernel log.
#
# Lab 19. Each step prints its name, so that a report can be matched with an operation.
# Lab VM only: a wrong module corrupts kernel memory.
# SPDX-License-Identifier: GPL-2.0-only
set -u
[ "$(hostname)" = vfs-lab ] || { echo "run this in the lab VM only" >&2; exit 2; }
dir=${1:?usage: trigger.sh DIR}
mnt=$(mktemp -d)
log() { echo "trigger: $*" > /dev/kmsg; }
rc=0
expect() { [ "$1" = "$2" ] || { printf "expected [%s], got [%s]\n" "$1" "$2"; rc=1; }; }

dmesg -C
insmod "$dir/memofs.ko" && mount -t memofs none "$mnt" || exit 1

log "step 1: write two memos, then list them"
echo "check the gasket" > "$mnt/pump"
echo "replace in May" > "$mnt/filter"
expect "$(printf 'memos: 2\n15 replace in May\\012\n17 check the gasket\\012')" "$(cat "$mnt/stats")"

log "step 2: write a memo of the maximum length, 64 bytes"
printf '%064d' 7 > "$mnt/full"
expect 64 "$(wc -c < "$mnt/full")"

log "step 3: remove a memo that is still open, then read it"
exec 3< "$mnt/pump"
rm "$mnt/pump"
expect "check the gasket" "$(cat <&3)"
exec 3<&-

log "step 4: unmount and unload"
umount "$mnt" && rmmod memofs || rc=1
rmdir "$mnt"
log "end"
dmesg
exit $rc
