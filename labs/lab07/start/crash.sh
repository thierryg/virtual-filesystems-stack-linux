#!/bin/sh
# crash.sh - starting point of step 5 of Lab 07. Replace each TODO.
#
# Needs ramblk loaded with wcache=1.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
dev=/dev/ramblk0 dbg=/sys/kernel/debug/ramblk0 mnt=${1:-/mnt/crash}
mkdir -p "$mnt"
mkfs.ext4 -q -F "$dev"
mount "$dev" "$mnt"

# TODO: write "precious" into $mnt/synced and make it durable
# TODO: write "precious" into $mnt/unsynced and leave it in the page cache
# TODO: cut the power with $dbg/power, unmount, restore the power
# TODO: mount again and print, for each file, "kept" or "lost"
umount "$mnt"
# TODO: check the filesystem with e2fsck -fn; $dev, $dbg and $mnt are all you need
echo "crash.sh: not finished: $dev $dbg $mnt"
