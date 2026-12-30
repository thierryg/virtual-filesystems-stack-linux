#!/bin/sh
# nbd.sh - one disk image, exported as a block device to two initiators.
#
# Teaches why a network block device needs exactly one initiator: each ext4
# believes that it owns the disk. Lab VM only. SPDX-License-Identifier: GPL-2.0-only
set -eu
here=$(dirname "$0")
lab="sh $here/../solution/nfs-lab.sh"
size=$((256 << 20))
trap 'umount /mnt/c1 /mnt/c2 2>/dev/null || true; pkill -f "nbd.py server" || true; $lab down' EXIT
$lab up > /dev/null
modprobe nbd
truncate -s $size /srv/disk.img
# -b 4096: a file system block cannot be smaller than the logical block of the device
mkfs.ext4 -q -F -b 4096 /srv/disk.img
$lab on srv python3 "$here/nbd.py" server /srv/disk.img 10809 &
sleep 1

i=0
for c in c1 c2; do
	$lab on $c python3 "$here/nbd.py" client /dev/nbd$i 10.9.0.1 10809 $size
	sleep 1
	mount /dev/nbd$i /mnt/$c
	i=$((i + 1))
done
echo one > /mnt/c1/from-c1
sync -f /mnt/c1
echo two > /mnt/c2/from-c2
sync -f /mnt/c2
echo "c1 sees: $(ls /mnt/c1)"
echo "c2 sees: $(ls /mnt/c2)"
umount /mnt/c1 /mnt/c2
echo "--- e2fsck of the image: both initiators wrote to it"
if e2fsck -fn /srv/disk.img; then echo "no damage detected this time"; else echo "nbd: ok, the damage is real"; fi
