#!/bin/sh
# dirty-run.sh - write a large file with low dirty limits while sampling the counters.
#
#   dirty-run.sh FILE CSV [BACKGROUND_MIB [LIMIT_MIB]]
#
# Teaches: the background threshold starts the flusher; the limit throttles the writer.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
file=$1; csv=$2; bg=${3:-32}; limit=${4:-96}
old_bg=$(cat /proc/sys/vm/dirty_background_ratio); old=$(cat /proc/sys/vm/dirty_ratio)
restore() { echo "$old_bg" > /proc/sys/vm/dirty_background_ratio; echo "$old" > /proc/sys/vm/dirty_ratio; }
trap restore EXIT INT TERM
echo $((bg << 20)) > /proc/sys/vm/dirty_background_bytes
echo $((limit << 20)) > /proc/sys/vm/dirty_bytes
sh "$(dirname "$0")/../../../src/11-tracing/dirty-pages.sh" 8 0.1 > "$csv" &
sleep 0.5
dd if=/dev/zero of="$file" bs=1M count=768 2>&1 | tail -n 1
wait $!
