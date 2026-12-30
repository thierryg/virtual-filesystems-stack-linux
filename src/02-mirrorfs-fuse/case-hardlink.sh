#!/bin/sh
# case-hardlink.sh - case study 2: two names of one file with the path-based API, and the
# writeback cache. Exit status 0 when the incoherence is reproduced. Lab VM, root.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd "$(dirname "$0")"
modprobe fuse 2>/dev/null || true
t=$(mktemp -d); mkdir "$t/lower" "$t/mnt"
trap 'fusermount3 -u -z "$t/mnt" 2>/dev/null || true; rm -rf "$t"' EXIT

for opts in '' ,writeback; do
	rm -f "$t/lower"/*
	echo old-data > "$t/lower/a"
	ln "$t/lower/a" "$t/lower/b"
	./mirrorfs -o "root=$t/lower,timeout=0$opts" "$t/mnt"
	echo "== mirrorfs ${opts#,}"
	cat "$t/mnt/a" "$t/mnt/b" > /dev/null
	stat -c '%n inode=%i links=%h' "$t/mnt/a" "$t/mnt/b" | sed "s,$t/mnt/,,"
	# The shell would close a duplicate of the descriptor, and close() flushes: use Python.
	python3 - "$t" > "$t/open" <<'P'
import os, sys
t = sys.argv[1]
def content(name):
    with open(t + name) as f:
        return f.read().strip()
fd = os.open(t + "/mnt/a", os.O_RDWR)
os.write(fd, b"new-data+more\n")
print(content("/mnt/b"), content("/lower/a"))
P
	read -r open lower < "$t/open"
	echo "a written, still open:   b='$open'  lower='$lower'"
	closed=$(cat "$t/mnt/b")
	echo "a closed:                b='$closed'  a='$(cat "$t/mnt/a")'"
	echo 2 > /proc/sys/vm/drop_caches
	echo "inode cache dropped:     b='$(cat "$t/mnt/b")'"
	fusermount3 -u "$t/mnt"
	if [ -z "$opts" ]; then
		[ "$open$closed" = "new-data+morenew-data+more" ] || { echo "unexpected"; exit 1; }
	else
		[ "$open" = old-data ] && [ "$closed" != new-data+more ] ||
			{ echo "not reproduced"; exit 1; }
	fi
done
