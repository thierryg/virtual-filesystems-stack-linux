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
	mkdir -p "$ro" "$rw" "$root"
	# TODO 1: open $system and $hash with veritysetup, as /dev/mapper/vroot.
	#         Root hash: ${ROOTHASH:-$(cat "$work/roothash")}
	# TODO 2: mount /dev/mapper/vroot on $ro: EROFS, read-only.
	# TODO 3: mount the writable layer on $rw: tmpfs when $1 is "tmpfs", else $data.
	# TODO 4: mount the overlay on $root. The upper and work directories are in $rw.
	echo "open: not written yet" >&2
	return 1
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
	# TODO 5: find a line of $work/tree/$1 in $system (grep -abo prints byte offsets),
	#         then overwrite one byte with dd. The partition is not mounted now.
	echo "corrupt $1: not written yet" >&2
	return 1
}

cmd=${1:?usage: secure-root.sh build|open|enter|close|corrupt}
shift
case $cmd in
build | open | enter | close | corrupt) "$cmd" "$@" ;;
*) echo "unknown command: $cmd" >&2; exit 2 ;;
esac
