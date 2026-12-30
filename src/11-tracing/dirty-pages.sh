#!/bin/sh
# dirty-pages.sh - sample the Dirty and Writeback counters of the page cache as CSV.
#
#   dirty-pages.sh SECONDS [INTERVAL]        prints: seconds,dirty_kib,writeback_kib
#
# Teaches: /proc/meminfo counters, the two numbers to watch during a large write.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
[ $# -ge 1 ] || { echo "usage: $0 SECONDS [INTERVAL]" >&2; exit 2; }
exec python3 - "$1" "${2:-0.2}" <<'PY'
import sys, time
end, step = float(sys.argv[1]), float(sys.argv[2])
start = time.monotonic()
print("seconds,dirty_kib,writeback_kib")
while (now := time.monotonic() - start) < end:
    m = dict(l.split(":") for l in open("/proc/meminfo"))
    print(f"{now:.1f},{int(m['Dirty'].split()[0])},{int(m['Writeback'].split()[0])}", flush=True)
    time.sleep(step)
PY
