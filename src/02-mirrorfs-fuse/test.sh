#!/bin/sh
# test.sh - functional checks of mirrorfs in each cache mode. Lab VM, root.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd "$(dirname "$0")"
fail() { echo "FAIL ($mode): $*"; exit 1; }
modprobe fuse 2>/dev/null || true
t=$(mktemp -d); lo=$t/lower; m=$t/mnt
mkdir "$lo" "$m"
trap 'fusermount3 -u -z "$m" 2>/dev/null || true; rm -rf "$t"' EXIT

one_mode() {
	mode=$1
	rm -rf "$lo"; mkdir "$lo"
	./mirrorfs -o "root=$lo,stats=$t/stats$2" "$m"
	seq 1 200000 > "$m/numbers"
	cmp "$m/numbers" "$lo/numbers" || fail "content"
	seq 200001 200010 >> "$m/numbers"
	[ "$(sync "$m/numbers"; tail -n 1 "$lo/numbers")" = 200010 ] || fail "append"
	[ "$(sed -n 150000p "$m/numbers")" = 150000 ] || fail "read back"
	truncate -s 100 "$m/numbers"
	[ "$(stat -c %s "$lo/numbers")" = 100 ] || fail "truncate"
	mkdir "$m/d"; ln -s ../numbers "$m/d/link"; ln "$m/numbers" "$m/d/hard"
	[ "$(readlink "$m/d/link")" = ../numbers ] || fail "symlink"
	[ "$(stat -c %h "$lo/numbers")" = 2 ] || fail "hard link"
	mv "$m/d/hard" "$m/renamed"
	[ ! -e "$lo/d/hard" ] && [ -e "$lo/renamed" ] || fail "rename"
	i=0; while [ $i -lt 1500 ]; do echo $i > "$lo/d/file-number-$i"; i=$((i + 1)); done
	[ "$(ls -l "$m/d" | grep -c file-number)" = 1500 ] || fail "large directory"
	(cd "$lo" && find . | sort) > "$t/a"; (cd "$m" && find . | sort) > "$t/b"
	cmp "$t/a" "$t/b" || fail "tree"
	exec 9<> "$m/renamed"
	rm "$m/renamed"		# libfuse renames it to .fuse_hidden* until the last close
	[ "$(head -c 2 <&9)" = 1 ] || fail "unlinked open file"
	exec 9>&-
	sleep 0.2
	[ -z "$(find "$lo" -name '.fuse_hidden*')" ] || fail "hidden file left behind"
	chmod 600 "$m/numbers"; [ "$(stat -c %a "$lo/numbers")" = 600 ] || fail "chmod"
	rm -r "$m/d"; [ ! -e "$lo/d" ] || fail "rm -r"
	getfattr --absolute-names --only-values -n user.mirrorfs.stats "$m" | grep -q '^write ' ||
		fail "live statistics"
	fusermount3 -u "$m"
	i=0; while [ ! -s "$t/stats" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
	grep -q '^read ' "$t/stats" || fail "statistics file"
	rm "$t/stats"
	echo "ok: $mode"
}
one_mode write-through ''
one_mode writeback ,writeback
one_mode direct ,direct
one_mode nosplice ,nosplice
one_mode keep ,keep,writeback,timeout=60
echo "PASS mirrorfs"
