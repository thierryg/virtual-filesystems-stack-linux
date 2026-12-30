#!/bin/sh
# test.sh - mount hellofs, compare the tree with the expected one, unmount. Lab VM, root.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd "$(dirname "$0")"
fail() { echo "FAIL: $*"; exit 1; }
modprobe fuse 2>/dev/null || true
m=$(mktemp -d)
trap 'fusermount3 -u -z "$m" 2>/dev/null || true; rmdir "$m" 2>/dev/null || true' EXIT
./hellofs -o who=tester "$m"
[ "$(ls "$m")" = hello ] || fail "directory listing"
[ "$(cat "$m/hello")" = "Hello, tester!" ] || fail "content"
[ "$(stat -c '%a %s %h %F' "$m/hello")" = "444 15 1 regular file" ] || fail "attributes"
[ "$(dd if="$m/hello" bs=1 skip=7 count=6 2>/dev/null)" = tester ] || fail "offset read"
! (echo x > "$m/hello") 2>/dev/null || fail "write must be refused"
! cat "$m/nothing" 2>/dev/null || fail "missing name must fail"
fusermount3 -u "$m"
! mountpoint -q "$m" || fail "still mounted"
./hellofs --help | grep -q 'who=NAME' || fail "help"
echo "PASS hellofs (FUSE)"
