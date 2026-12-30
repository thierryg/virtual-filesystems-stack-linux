#!/bin/sh
# test.sh - load hellofs.ko and check it, in the lab VM, as root. When the FUSE version is
# built, both trees are compared: same names, modes, sizes, link counts, and content.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")"
fail() { echo "FAIL: $*"; exit 1; }
k=$(mktemp -d); u=$(mktemp -d)
cleanup() {
	umount "$k" 2>/dev/null || true
	fusermount3 -u -z "$u" 2>/dev/null || true
	rmmod hellofs 2>/dev/null || true
	rmdir "$k" "$u" 2>/dev/null || true
}
trap cleanup EXIT
tree() { (cd "$1" && find . -printf '%P %y %m %n %s\n' | sort | grep -v '^ d' && cat hello); }

grep -q hellofs /proc/filesystems && fail "already registered"
insmod hellofs.ko
grep -q '^nodev.hellofs$' /proc/filesystems || fail "/proc/filesystems"
mount -t hellofs -o who=tester none "$k"
[ "$(cat "$k/hello")" = "Hello, tester!" ] || fail "content"
[ "$(stat -c '%a %s %h %F' "$k/hello")" = "444 15 1 regular file" ] || fail "attributes"
[ "$(dd if="$k/hello" bs=1 skip=7 count=6 2>/dev/null)" = tester ] || fail "offset read"
grep " $k hellofs " /proc/mounts | grep -q who=tester || fail "show_options"
! touch "$k/new" 2>/dev/null || fail "creation must be refused"
! rmmod hellofs 2>/dev/null || fail "the module is in use"
long=$(printf '%0100d' 0)
! mount -t hellofs -o "who=$long" none "$k" 2>/dev/null || fail "long name must be refused"
! mount -t hellofs -o bogus none "$k" 2>/dev/null || fail "unknown option must be refused"

if [ -x ../01-hellofs-fuse/hellofs ]; then
	modprobe fuse 2>/dev/null || true
	../01-hellofs-fuse/hellofs -o who=tester "$u"
	[ "$(tree "$k")" = "$(tree "$u")" ] || fail "kernel and FUSE trees differ"
	echo "same tree as the FUSE version"
	fusermount3 -u "$u"
fi
i=0
while [ $i -lt 50 ]; do umount "$k"; mount -t hellofs none "$k"; i=$((i + 1)); done
umount "$k"
rmmod hellofs
! grep -q hellofs /proc/filesystems || fail "still registered"
echo "PASS hellofs (kernel)"
