#!/bin/sh
# check.sh - Lab 16: record and decode the requests behind cat and ls -l. Lab VM, root.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src/01-hellofs-fuse
fail() { echo "FAIL: $*"; exit 1; }
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
dec="python3 $here/solution/fusedec.py"
modprobe fuse 2>/dev/null || true

echo "== build hellofs and record two traces"
make -s -C "$src"
HELLOFS=$src/hellofs sh "$here/solution/trace.sh" "$t"
grep -q 'Hello, lab16!' "$t/cat.out" || fail "cat output"

echo "== requests of cat hello"
$dec "$t/cat.trace"
echo "== requests of ls -l"
$dec "$t/ls.trace"

# contains_in_order LOG NAME...: the requests appear in this order (others may be between)
contains_in_order() {
	log=$1; shift
	$dec --opcodes "$log" | python3 -c '
import sys
names = iter(sys.stdin.read().split())
sys.exit(not all(want in names for want in sys.argv[1:]))' "$@"
}
echo "== checks"
contains_in_order "$t/cat.trace" LOOKUP OPEN READ FLUSH RELEASE || fail "sequence of cat"
echo "ok: cat   = LOOKUP OPEN READ FLUSH RELEASE"
contains_in_order "$t/ls.trace" GETATTR OPENDIR READDIRPLUS RELEASEDIR || fail "sequence of ls"
echo "ok: ls -l = GETATTR OPENDIR READDIRPLUS RELEASEDIR"
$dec "$t/cat.trace" | grep -q -- "-> .* LOOKUP .*nodeid=1 .*'hello'" || fail "arguments of LOOKUP"
echo "ok: the name in LOOKUP is decoded"
! python3 "$here/start/fusedec.py" "$t/cat.trace" 2>/dev/null || fail "start/ is already solved"
echo "PASS lab16"
