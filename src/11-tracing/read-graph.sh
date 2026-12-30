#!/bin/sh
# read-graph.sh - kernel call graph of exactly one pread(), from vfs_read() to the driver.
#
#   read-graph.sh [-c] [-d DEPTH] FILE [OFFSET [LENGTH]]
#
#   -c         cold read: drop the clean cached pages of FILE first
#   -d DEPTH   limit the depth of the graph (0 = no limit)
#
# Teaches: the function_graph tracer, set_graph_function and set_ftrace_pid.
# The traced process turns the tracer on right before pread() and off right after,
# so the graph holds one system call and nothing of the interpreter start-up.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
T=/sys/kernel/tracing
cold=0; depth=0
while getopts cd: o; do
	case $o in
	c) cold=1 ;;
	d) depth=$OPTARG ;;
	*) echo "usage: $0 [-c] [-d DEPTH] FILE [OFFSET [LENGTH]]" >&2; exit 2 ;;
	esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || { echo "usage: $0 [-c] [-d DEPTH] FILE [OFFSET [LENGTH]]" >&2; exit 2; }
[ -w $T/current_tracer ] || { echo "$0: needs root and tracefs" >&2; exit 1; }

cleanup() {
	echo 0 > $T/tracing_on
	echo nop > $T/current_tracer
	: > $T/set_graph_function
	: > $T/set_graph_notrace
	: > $T/set_ftrace_pid
	echo 0 > $T/max_graph_depth
	echo 1 > $T/tracing_on
}
trap cleanup EXIT INT TERM

echo 0 > $T/tracing_on
echo nop > $T/current_tracer
echo 16384 > $T/buffer_size_kb
echo vfs_read > $T/set_graph_function
# Interrupts that land in the middle of the call are noise here.
for f in irq_enter_rcu __irq_exit_rcu sysvec_apic_timer_interrupt; do
	echo $f >> $T/set_graph_notrace 2>/dev/null || true
done
echo "$depth" > $T/max_graph_depth
echo function_graph > $T/current_tracer
: > $T/trace

python3 - "$cold" "$1" "${2:-0}" "${3:-4096}" <<'PY'
import os, sys
cold, path, off, length = int(sys.argv[1]), sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
fd = os.open(path, os.O_RDONLY)
if cold:
    os.fsync(fd)
    os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)
with open("/sys/kernel/tracing/set_ftrace_pid", "w") as f:
    f.write(str(os.getpid()))
on = os.open("/sys/kernel/tracing/tracing_on", os.O_WRONLY)
os.write(on, b"1")
data = os.pread(fd, length, off)
os.write(on, b"0")
print(f"# pread({path}, {length}, {off}) = {len(data)}", file=sys.stderr)
PY
cat $T/trace
