#!/bin/sh
# check.sh - verify lab 12: the text parser and statmount() describe the same mounts.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")/../.."
make -s -C src/09-mount-api
make -s -C labs/lab12/start
make -s -C labs/lab12/solution
fail() { echo "FAIL: $*"; exit 1; }
sh labs/lab12/start/hard-mounts.sh

labs/lab12/solution/mntparse > /tmp/text
src/09-mount-api/lsmnt -q > /tmp/binary
diff /tmp/text /tmp/binary || fail 'mntparse and lsmnt -q differ'
grep -q '"/mnt/hard/two words"' /tmp/text || fail 'the test mounts are missing'
echo "ok: $(wc -l < /tmp/text) mounts, same fields in both outputs"

# lsmnt -i rebuilds whole lines. Compare them with the kernel's own text.
cat /proc/self/mountinfo > /tmp/kernel
src/09-mount-api/lsmnt -i > /tmp/rebuilt
diff /tmp/kernel /tmp/rebuilt || fail 'lsmnt -i differs from /proc/self/mountinfo'
echo 'ok: mountinfo rebuilt from statmount(), line by line'

if labs/lab12/start/mntparse > /dev/null 2>&1; then fail 'the starting point already works'; fi

mkdir -p /mnt/w
for how in poll fanotify; do
    src/09-mount-api/mntwatch $how 3 > /tmp/$how &
    watcher=$!
    until grep -q start /tmp/$how; do sleep 0.1; done
    mount -t tmpfs watched /mnt/w
    sleep 0.3
    umount /mnt/w
    wait $watcher
    sed "s/^/$how: /" /tmp/$how
done
grep -q 'changed (POLLPRI POLLERR)' /tmp/poll || fail 'poll() saw nothing'
grep -q 'attach mount .* tmpfs on /mnt/w' /tmp/fanotify || fail 'no attach event'
grep -q 'detach mount' /tmp/fanotify || fail 'no detach event'
echo 'PASS lab12'
