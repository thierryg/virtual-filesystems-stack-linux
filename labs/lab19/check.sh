#!/bin/sh
# check.sh [DIR] - lab 19: the module of DIR (default: the solution) works in silence, and
# the module of start/ triggers one lockdep report and two KASAN reports.
#
# The order matters: the first report of any kind turns lockdep off until the next boot, so
# the correct module is tested first. vm.env asks KASAN for more than one report.
# shellcheck disable=SC2317  # functions called through ok()
# SPDX-License-Identifier: GPL-2.0-only
cd "$(dirname "$0")" || exit 1
good=${1:-solution}
good=${good#labs/lab19/}
n=0 failed=0
ok() { # ok TEXT COMMAND...
	text=$1; shift; n=$((n + 1))
	if "$@" > /tmp/check.out 2>&1; then echo "ok $n - $text"
	else echo "FAIL $n - $text"; sed 's/^/    /' /tmp/check.out; failed=1; fi
}
lockdep_on() { grep 'debug_locks: *1$' /proc/lockdep_stats; }
silent() { ! grep -E 'BUG:|WARNING:|Oops|possible (circular|recursive)' "$1"; }
no_leak() { # kmemleak needs two scans to be sure of an object
	k=/sys/kernel/debug/kmemleak
	echo scan > "$k"; sleep 6; echo scan > "$k"
	! grep -A 12 memofs "$k"
}
report() { grep -F "$2" "$1" && grep -A 40 -F "$2" "$1" | grep -F "$3"; }
one_boot() { grep -qw kasan_multi_shot /proc/cmdline; }

ok "the kernel reports more than one KASAN error (vm.env)" one_boot
for d in "$good" start; do ok "$d builds without a warning" sh -c "
	make -C $d > /tmp/build.log 2>&1 && ! grep -i warning: /tmp/build.log | grep -v pahole || { cat /tmp/build.log; false; }"; done

ok "lockdep is active before the test" lockdep_on
echo clear > /sys/kernel/debug/kmemleak
ok "$good: the operations give the right result" sh -c "sh start/trigger.sh $good > /tmp/good.log"
ok "$good: no report in the kernel log" silent /tmp/good.log
ok "$good: lockdep is still active, so its silence means something" lockdep_on
ok "$good: no leaked object" no_leak

sh start/trigger.sh start > /tmp/bad.log
ok "start: lockdep reports a circular dependency, on a memo lock" \
	report /tmp/bad.log "possible circular locking dependency" "&memo->lock"
ok "start: ... and it is off after this report" sh -c '! grep "debug_locks: *1$" /proc/lockdep_stats'
ok "start: KASAN reports a write outside a buffer" \
	report /tmp/bad.log "BUG: KASAN: slab-out-of-bounds" "memofs_write"
ok "start: KASAN reports a use after free" \
	report /tmp/bad.log "BUG: KASAN: slab-use-after-free" "memofs_read"
ok "start: ... and names the function that freed the object" \
	sh -c 'grep -A 60 "slab-use-after-free" /tmp/bad.log | grep -A 12 "^.*Freed by task" | grep memofs_unlink'
mkdir -p /work/out && cp /tmp/good.log /tmp/bad.log /work/out/
exit $failed
