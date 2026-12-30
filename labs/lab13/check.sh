#!/bin/sh
# check.sh - lab 13: each optimization changes the counter that it should change.
#
# Times depend on the machine, so the checks use counters: system calls, flushes,
# requests, and dirty memory.
# SPDX-License-Identifier: GPL-2.0-only
cd "$(dirname "$0")" || exit 1
n=0 failed=0
ok() { # ok TEXT COMMAND...
	text=$1; shift; n=$((n + 1))
	if "$@" > /tmp/check.out 2>&1; then echo "ok $n - $text"
	else echo "FAIL $n - $text"; sed 's/^/    /' /tmp/check.out; failed=1; fi
}
# value CASE UNIT: the number before UNIT in the line of CASE
value() { awk -v c="$1" -v u="$2" '$1 == c { for (i = 2; i <= NF; i++) if ($i == u) print $(i - 1) }' /tmp/lab13.txt; }
calls() { awk -v c="write-$1:" '$3 == c { print $4 }' /tmp/lab13.txt; }

gcc -Wall -Wextra -Werror -O2 -o /tmp/start start/reclog.c && gcc -Wall -Wextra -Werror -O2 -o /tmp/end solution/reclog.c || exit 1
/tmp/start /mnt/a 1000 && /tmp/end -b 4096 -g 16 -p /mnt/b 1000 && /tmp/end -z -b 4096 /mnt/c 1000
ok "all versions write the same log" sh -c 'cmp /mnt/a /mnt/b && cmp /mnt/a /mnt/c'

RUNS=${RUNS:-3} bash "${LAB_DIR:-solution}/bench.sh" all > /tmp/lab13.txt 2>&1
ok "the five steps run" test $? -eq 0
cat /tmp/lab13.txt
ok "larger writes: at least 100 times fewer system calls" \
	test "$(calls 128)" -gt $((100 * $(calls 65536)))
ok "one flush or more for each record without group commit" test "$(value group-1 flushes)" -ge 512
ok "group commit of 64: at least 20 times fewer flushes" \
	test "$(value group-1 flushes)" -gt $((20 * $(value group-64 flushes)))
ok "a zero-filled log writes at most half the data of an appended one" \
	test "$((2 * $(value zero-filled KiB)))" -lt "$(value append KiB)"
ok "readahead of 1024 KiB: at least 10 times fewer reads than 16 KiB" \
	test "$(value readahead-16 reads)" -gt $((10 * $(value readahead-1024 reads)))
ok "dirty limits in bytes bound the dirty memory to 64 MiB" test "$(value dirty-bytes KiB)" -lt 65536
ok "the default ratio allowed more" test "$(value dirty-ratio KiB)" -gt "$(value dirty-bytes KiB)"
exit $failed
