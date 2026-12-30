#!/bin/sh
# prepare.sh - make a small ext4 filesystem on the virtio disk, with one 1 MiB file.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
mnt=${1:-/mnt/lab01}
mkdir -p "$mnt"
mountpoint -q "$mnt" || { mkfs.ext4 -q -F /dev/vda; mount /dev/vda "$mnt"; }
head -c 1048576 /dev/urandom > "$mnt/data"
sync
echo "$mnt/data is ready"
