#!/bin/sh
# campaign.sh - run parts of the "vm" campaign, one lab VM per part, and keep the results.
#
#   src/10-io-bench/campaign.sh overhead-1q engines     these parts
#   src/10-io-bench/campaign.sh all                     every part, about 45 minutes
#   SMOKE=1 src/10-io-bench/campaign.sh all             one-second runs, not kept
#
# Run it on an idle host: other work on the CPUs of the VM changes every number.
# Results: results/vm/PART/*.json (raw) and results/vm/PART.csv (medians).
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")/../.."
bench=src/10-io-bench
[ $# -gt 0 ] || { sed -n '2,10s/^# \{0,1\}//p' "$0"; exit 2; }
if [ "$1" = all ]; then
	# shellcheck disable=SC2046
	set -- $(python3 $bench/iobench.py list | awk '$1 != "total" { print $1 }')
fi
short=""
[ -z "${SMOKE:-}" ] || short="--runtime 1 --ramp 0 --repeat 1"
failed=""
for part; do
	echo "=== $part, host load $(cut -d' ' -f1 /proc/loadavg)"
	vm=build/vm/perf-$part
	if VM_KERNEL=perf VM_NAME=perf-$part VM_MEM=${VM_MEM:-4G} VM_TIMEOUT=600 \
		docker/lab/run.sh "python3 $bench/iobench.py run --lab $short -o out $part"
	then
		[ -z "$short" ] || continue
		rm -rf "results/vm/$part"; mkdir -p results/vm
		cp -r "$vm/vm/$part" results/vm/
		python3 $bench/report.py "results/vm/$part"
	else
		failed="$failed $part"
	fi
done
[ -z "$failed" ] || { echo "failed:$failed" >&2; exit 1; }
