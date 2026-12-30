#!/bin/sh
# setup.sh - lab 20: build and start the gateway of the capstone, inside the lab VM.
#
#   setup.sh build     images and partitions (erases /dev/vda and /dev/nvme0n1)
#   setup.sh up        NFS server, slow "eMMC", EROFS root, overlay, share
#   setup.sh cut       change the settings, then take the server off the network; "join" brings it back
#   setup.sh down      undo "up"
#
# Teaches how the layers of an embedded product stack up. The root tree is /mnt/gw/root:
#
#   /                  overlay: lower = EROFS on vda1, upper = ext4 on vda2
#   /srv/share         NFSv4.2 from the network namespace "srv" (ext4 on nvme0n1)
#   vda2               behind dm-delay: a model of a slow eMMC, not a measurement of one
#
# The network comes from labs/lab10/solution/nfs-lab.sh. SPDX-License-Identifier: GPL-2.0-only
set -eu
[ "$(hostname)" = vfs-lab ] || { echo "run this in the lab VM only" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
nfslab=$here/../../lab10/solution/nfs-lab.sh
work=/tmp/gateway gw=/mnt/gw
export DM_DISABLE_UDEV=1 DISK=/dev/nvme0n1
READ_MS=1 WRITE_MS=5 FLUSH_MS=25         # delays of the eMMC model

program() {                              # copy a program and its libraries
	src=$(readlink -f "$(command -v "$1")")
	install -D "$src" "$work/tree/bin/$1"
	ldd "$src" | grep -o '/[^ ]*' | while read -r lib; do
		install -D "$(readlink -f "$lib")" "$work/tree$lib"
	done
}

build() {
	rm -rf "$work"
	for d in bin etc proc srv/share var/log; do mkdir -p "$work/tree/$d"; done
	for p in sh cat ls; do program $p; done
	echo "gateway image 1" > "$work/tree/etc/release"
	# The history of the factory test, shipped by mistake in the image
	yes '2026-01-01 factory: self-test step passed, all channels nominal' |
		head -c 16M > "$work/tree/var/log/gateway.log"
	printf '%s\n' 'label: gpt' 'size=64M, name=system' 'name=data' |
		sfdisk --quiet --wipe always /dev/vda
	mkfs.erofs --quiet -zlz4 -T 0 "$work/system.erofs" "$work/tree"
	dd if="$work/system.erofs" of=/dev/vda1 bs=1M conv=fsync status=none
	mkfs.ext4 -q -F -L data -E lazy_itable_init=0,lazy_journal_init=0 /dev/vda2
}

up() {
	modprobe -a erofs overlay dm-delay
	sh "$nfslab" up > "$work/nfs.log" 2>&1
	echo "period_ms=50" > /srv/export/gateway.conf
	sh "$nfslab" mount c1 vers=4.2,hard

	dmsetup create emmc --table "0 $(blockdev --getsz /dev/vda2) delay \
/dev/vda2 0 $READ_MS /dev/vda2 0 $WRITE_MS /dev/vda2 0 $FLUSH_MS"
	mkdir -p $gw/ro $gw/rw $gw/root
	mount -t erofs -o ro /dev/vda1 $gw/ro
	mount -t ext4 -o noatime,nosuid,nodev /dev/mapper/emmc $gw/rw
	mkdir -p $gw/rw/upper $gw/rw/work
	mount -t overlay -o "lowerdir=$gw/ro,upperdir=$gw/rw/upper,workdir=$gw/rw/work" gateway $gw/root
	mount --bind /mnt/c1 $gw/root/srv/share
}

down() {
	pkill -x gateway 2>/dev/null || true
	sh "$nfslab" join
	for m in $gw/root/srv/share $gw/root $gw/rw $gw/ro; do
		! mountpoint -q "$m" || umount "$m"
	done
	[ ! -e /dev/mapper/emmc ] || dmsetup remove --retry emmc
	sh "$nfslab" down
}

case ${1:-} in
build | up | down) "$1" ;;
cut)	# The operator changes the settings, then the cable fails. The change recalls the
	# read delegation of the client; with one, it would open the file without the server.
	echo "period_ms=50" > /srv/export/gateway.conf; sleep 0.5
	sh "$nfslab" cut ;;
join) sh "$nfslab" join ;;
*) sed -n '4,7s/^# \{0,1\}//p' "$0"; exit 2 ;;
esac
