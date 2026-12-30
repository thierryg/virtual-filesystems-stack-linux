#!/bin/sh
# crash.sh - what does fsync() guarantee? Cut the power of ramblk0 and look.
#
# Needs ramblk loaded with wcache=1. Prints one line per file: "kept" or "lost".
# SPDX-License-Identifier: GPL-2.0-only
set -eu
dev=/dev/ramblk0 dbg=/sys/kernel/debug/ramblk0 mnt=${1:-/mnt/crash}
mkdir -p "$mnt"
mkfs.ext4 -q -F "$dev"
mount "$dev" "$mnt"

echo "precious" > "$mnt/synced"
sync "$mnt/synced"                      # fsync(): data, journal commit, device flush
echo "precious" > "$mnt/unsynced"       # still in the page cache

echo 0 > $dbg/power                     # the volatile cache is lost, all I/O fails
umount "$mnt"                           # the kernel complains: expected
echo 1 > $dbg/power

mount "$dev" "$mnt"                     # journal recovery
for f in synced unsynced; do
    if [ "$(cat "$mnt/$f" 2>/dev/null)" = precious ]; then echo "$f: kept"; else echo "$f: lost"; fi
done
umount "$mnt"
e2fsck -fn "$dev" >/dev/null 2>&1 && echo "e2fsck: clean"
