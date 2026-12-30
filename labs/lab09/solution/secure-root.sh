#!/bin/sh
# secure-root.sh - EROFS image, protected by dm-verity, with a writable overlay.
#
# Teaches the order of the layers of a secure embedded root file system:
#   partition -> dm-verity -> EROFS (read-only) -> overlayfs (writable view)
#
#   secure-root.sh build            create the image, the hash tree and the data partition
#   secure-root.sh open [tmpfs]     mount the stack on /mnt/root; tmpfs: volatile upper layer
#   secure-root.sh enter CMD...     run a command with the stack as its root directory
#   secure-root.sh close            undo open
#   secure-root.sh corrupt FILE     flip one byte of FILE, on the partition, below dm-verity
#
# Uses /dev/vda (DISK=...) and erases it. Lab VM only.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
disk=${DISK:-/dev/vda}
system=${disk}1 hash=${disk}2 data=${disk}3
work=/tmp/secure-root
ro=/mnt/ro rw=/mnt/rw root=/mnt/root
export DM_DISABLE_UDEV=1                 # no udevd in the lab VM

copy_program() {                         # a program and the libraries that it needs
	src=$(readlink -f "$(command -v "$1")")
	install -D "$src" "$work/tree/bin/$1"
	ldd "$src" | grep -o '/[^ ]*' | while read -r lib; do
		install -D "$(readlink -f "$lib")" "$work/tree$lib"
	done
}

build() {
	rm -rf "$work"
	mkdir -p "$work/tree/bin" "$work/tree/etc" "$work/tree/proc" "$work/tree/old" "$work/tree/usr/share"
	for p in sh cat ls touch mount umount; do copy_program "$p"; done
	echo "image version 1" > "$work/tree/etc/release"
	i=0
	while [ $i -lt 1000 ]; do
		printf 'calibration record %05d: do not modify\n' $i
		i=$((i + 1))
	done > "$work/tree/usr/share/calibration.txt"

	printf '%s\n' 'label: gpt' 'size=64M, name=system' 'size=8M, name=hash' 'name=data' |
		sfdisk --quiet --wipe always "$disk"
	mkfs.erofs --quiet -T 0 "$work/system.erofs" "$work/tree"
	dd if="$work/system.erofs" of="$system" bs=1M conv=fsync status=none
	# The root hash is the only value to trust: a product signs it, or puts it
	# in the signed kernel command line. Here it is a file.
	veritysetup format --data-blocks=$(($(stat -c %s "$work/system.erofs") / 4096)) \
		"$system" "$hash" | tee "$work/verity.txt"
	awk '/^Root hash/ { print $3 }' "$work/verity.txt" > "$work/roothash"
	mkfs.ext4 -q -F -L data "$data"
}

open() {
	veritysetup open "$system" vroot "$hash" "${ROOTHASH:-$(cat "$work/roothash")}"
	mkdir -p "$ro" "$rw" "$root"
	mount -t erofs -o ro /dev/mapper/vroot "$ro"
	if [ "${1:-}" = tmpfs ]; then
		mount -t tmpfs -o size=16m,mode=755 overlay-rw "$rw"
	else
		mount -t ext4 -o noatime,nosuid,nodev "$data" "$rw"
	fi
	mkdir -p "$rw/upper" "$rw/work"      # same file system: overlayfs renames between them
	mount -t overlay -o "lowerdir=$ro,upperdir=$rw/upper,workdir=$rw/work" root "$root"
}

enter() {                                # what switch_root does, for one command
	# shellcheck disable=SC2016
	unshare --mount --propagation private sh -c '
		cd "$1" && shift
		pivot_root . old && export PATH=/bin
		mount -t proc proc /proc
		umount -l /old
		exec "$@"' sh "$root" "$@"
}

close() {
	for m in "$root" "$rw" "$ro"; do ! mountpoint -q "$m" || umount "$m"; done
	[ ! -e /dev/mapper/vroot ] || veritysetup close vroot
}

corrupt() {
	marker=$(sed -n "$(($(wc -l < "$work/tree/$1") / 2 + 1))p" "$work/tree/$1")
	offset=$(grep -abo -m 1 -F "$marker" "$system" | head -n 1 | cut -d: -f1)
	echo "flip one byte at offset $offset of $system (block $((offset / 4096)))"
	printf '#' | dd of="$system" bs=1 seek="$offset" conv=notrunc,fsync status=none
}

cmd=${1:?usage: secure-root.sh build|open|enter|close|corrupt}
shift
case $cmd in
build | open | enter | close | corrupt) "$cmd" "$@" ;;
*) echo "unknown command: $cmd" >&2; exit 2 ;;
esac
