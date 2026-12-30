#!/bin/sh
# case-mmap.sh - case study 1: shared mmap() of a direct_io file. Lab VM, root.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd "$(dirname "$0")"
modprobe fuse 2>/dev/null || true
t=$(mktemp -d); mkdir "$t/lower" "$t/mnt"
trap 'fusermount3 -u -z "$t/mnt" 2>/dev/null || true; rm -rf "$t"' EXIT
echo 'hello mmap' > "$t/lower/f"

try() {	# try OPTIONS EXPECTED...
	opts=$1; shift
	./mirrorfs -o "root=$t/lower$opts" "$t/mnt"
	for flag in MAP_SHARED MAP_PRIVATE; do
		got=$(python3 - "$t/mnt/f" $flag <<'P'
import errno, mmap, os, sys
fd = os.open(sys.argv[1], os.O_RDONLY)
try:
    m = mmap.mmap(fd, 11, flags=getattr(mmap, sys.argv[2]), prot=mmap.PROT_READ)
    print("ok:", m[:10].decode())
except OSError as e:
    print(errno.errorcode[e.errno])
P
		)
		printf '%-24s %-12s %s\n' "${opts:-(default)}" $flag "$got"
		[ "${got%%:*}" = "$1" ] || { echo "unexpected: wanted $1"; exit 1; }
		shift
	done
	fusermount3 -u "$t/mnt"
}
try '' ok ok
try ,direct ENODEV ok
try ,direct,direct_mmap ok ok
