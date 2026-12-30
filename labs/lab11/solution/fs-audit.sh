#!/bin/sh
# fs-audit.sh - state of every filesystem type that the running kernel could use.
#
#   registered   listed in /proc/filesystems
#   loadable     a module with the alias fs-NAME exists, a mount would load it
#   blocked      the module exists, but modprobe is configured to refuse it
# SPDX-License-Identifier: GPL-2.0-only
set -eu
dir=/lib/modules/$(uname -r)
awk '{ print $NF, "registered" }' /proc/filesystems
sed -n 's/^alias fs-\([^ ]*\) .*/\1/p' "$dir/modules.alias" | sort -u | while read -r fs; do
    if awk -v f="$fs" '$NF == f { found = 1 } END { exit !found }' /proc/filesystems; then
        continue
    fi
    # -n: dry run, -v: print the actions. The kernel runs the same lookup with -q.
    case $(modprobe -n -v "fs-$fs" 2>&1) in
        *"install /bin/false"*|*"install /bin/true"*|*"not found"*) echo "$fs blocked" ;;
        *) echo "$fs loadable" ;;
    esac
done
