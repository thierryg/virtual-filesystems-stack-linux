#!/bin/sh
# check.sh - lab 10: close-to-open consistency and server loss are observed.
# LAB_DIR=start checks your own cto.py. SPDX-License-Identifier: GPL-2.0-only
# shellcheck disable=SC2086,SC2317
cd "$(dirname "$0")" || exit 1
s="sh solution/nfs-lab.sh"
cto="python3 ${LAB_DIR:-solution}/cto.py /mnt/c1 /mnt/c2"
n=0 failed=0
ok() { # ok TEXT COMMAND...
	text=$1; shift; n=$((n + 1))
	if "$@" > /tmp/check.out 2>&1; then echo "ok $n - $text"
	else echo "FAIL $n - $text"; sed 's/^/    /' /tmp/check.out; failed=1; fi
}
not() { ! "$@"; }
sees() { grep "^$1\." /tmp/cto | grep -qw "$2"; }
gone() { ! ps -o stat= -p "$1" | grep -q "^[^Z]"; }
state() { ps -o stat=,wchan:24= -p "$1"; }

ok "server and clients start" $s up
ok "client 1 mounts with NFSv4.2" $s mount c1 vers=4.2,timeo=30,retrans=1
ok "client 2 mounts with NFSv3 and a long attribute cache" \
	env EXPORT=/srv/export $s mount c2 vers=3,nolock,actimeo=60

[ $failed = 0 ] || exit 1

$cto > /tmp/cto 2>&1
sed 's/^/    /' /tmp/cto
ok "the reader starts with the first content" sees 1 one
ok "before close() the reader sees the old content" sees 2 one
ok "after close() the old descriptor still sees it" sees 3 one
ok "after a new open() the reader sees the new content" sees 4 two
ok "the open also refreshed the old descriptor" sees 5 two

ok "client 2 mounts again: NFSv4.2, softerr" \
	sh -c "umount /mnt/c2 && $s mount c2 vers=4.2,softerr,timeo=30,retrans=1"
echo data > /mnt/c1/data
sync
echo 3 > /proc/sys/vm/drop_caches
dmesg -C
$s cut
cat /mnt/c1/data > /tmp/hard 2>&1 & hard=$!
sleep 1
cat /mnt/c1/data > /dev/null 2>&1 & victim=$!
python3 solution/reader.py /mnt/c1/data & handler=$!
start=$(date +%s)
ok "soft mount: the read fails" not cat /mnt/c2/data
echo "    after $(($(date +%s) - start)) s: $(cat /tmp/check.out)"
echo "    hard mount: $(state $hard)"
ok "hard mount: the reader is still blocked, in state D" sh -c "ps -o stat= -p $hard | grep -q D"
ok "the kernel reports the loss" sh -c 'dmesg | grep "not responding"'
sed 's/^/    /' /tmp/check.out
kill -TERM $victim $handler; sleep 1
ok "a fatal signal ends a blocked reader: SIGTERM without a handler" gone $victim
ok "a handler makes SIGTERM useless: this reader stays blocked" not gone $handler
kill -KILL $handler; sleep 1
ok "SIGKILL always works" gone $handler
$s join
wait $hard
ok "the server is back: the blocked read completes" grep -q data /tmp/hard
ok "everything is undone" $s down
exit $failed
