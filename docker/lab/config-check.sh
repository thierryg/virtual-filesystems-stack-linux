#!/bin/sh
# config-check.sh .config FRAGMENT... - fail if an option of a fragment was dropped.
# SPDX-License-Identifier: GPL-2.0-only
rc=0; config=$1; shift
for f in "$@"; do
    while IFS= read -r l; do
        case $l in
        CONFIG_*) grep -qxF "$l" "$config" || { echo "$f: not set as asked: $l" >&2; rc=1; } ;;
        "# CONFIG_"*" is not set") o=${l#\# }; o=${o%% *}
            ! grep -q "^$o=" "$config" || { echo "$f: still set: $o" >&2; rc=1; } ;;
        esac
    done < "$f"
done
exit $rc
