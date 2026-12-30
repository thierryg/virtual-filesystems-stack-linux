#!/bin/sh
# run-labs.sh [-j N] [LAB...] - run labs/labNN/check.sh, each in its own VM, N at a time.
#
# A lab may set VM_* variables in labs/labNN/vm.env. Logs: build/vm/labNN/. The exit
# status is non-zero when a lab fails.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")/.."
jobs=3
if [ "${1:-}" = -j ]; then jobs=$2; shift 2; fi
# shellcheck disable=SC2046
[ $# -gt 0 ] || set -- $(cd labs && ls -d lab[0-9][0-9])
mkdir -p build/vm
# shellcheck disable=SC2016
printf '%s\n' "$@" | xargs -P "$jobs" -I{} sh -c '
    [ ! -f labs/$1/vm.env ] || { set -a; . ./labs/$1/vm.env; set +a; }
    if VM_NAME=$1 docker/lab/run.sh "bash labs/$1/check.sh" > "build/vm/$1.log" 2>&1; then
        echo "PASS $1"
    else
        echo "FAIL $1 (build/vm/$1.log)"; exit 1
    fi' sh {}
