#!/bin/bash
# check.sh - lab 20: the prepared gateway has its three problems, the trace shows them, and
# the changes of the solution remove them. The numbers are those of a model in a VM.
# shellcheck disable=SC2317  # functions called through ok()
# SPDX-License-Identifier: GPL-2.0-only
cd "$(dirname "$0")" || exit 1
n=0 failed=0
ok() { # ok TEXT COMMAND...
	text=$1; shift; n=$((n + 1))
	if "$@" > /tmp/check.out 2>&1; then echo "ok $n - $text"
	else echo "FAIL $n - $text"; sed 's/^/    /' /tmp/check.out; failed=1; fi
}
S=start/setup.sh root=/mnt/gw/root
run() { timeout 60 python3 start/gateway.py "$@" | tee -a /tmp/runs; }
get() { sed -n "s/.* $1=\([0-9.]*\).*/\1/p" <<< "$2"; }
less() { awk -v a="$1" -v b="$2" 'BEGIN { print a, b; exit !(a != "" && a + 0 < b + 0) }'; }
fstype() { [ "$(findmnt -no FSTYPE --target "$1" | tail -n 1)" = "$2" ]; }

sh $S build && sh $S up || exit 1
findmnt -o TARGET,SOURCE,FSTYPE | grep -E 'TARGET|gw|emmc'
ok "the root is an overlay" fstype $root overlay
ok "its lower layer is EROFS" fstype /mnt/gw/ro erofs
ok "the share is NFSv4" fstype $root/srv/share nfs4
ok "programs of the image run in the root" sh -c "chroot $root cat /etc/release | grep image"
ok "the log is only in the image before the start" test ! -e /mnt/gw/rw/upper/var/log/gateway.log

total() { awk -F'[]: []+' -v k="$1" 'index($0, k) == 1 { print $NF }' /tmp/where; }
traced() { # traced OPTIONS...: run the gateway under where.bt; the result is in $result
	bpftrace solution/where.bt > /tmp/where 2>&1 & trace=$!
	for _ in $(seq 60); do ! grep -q Attached /tmp/where || break; sleep 0.5; done
	result=$(run "$@"); echo "$result"
	pkill -INT -x bpftrace; wait $trace; grep '^@' /tmp/where
}
echo "--- as delivered"
traced --cycles 60; base=$result
ok "the first cycle is longer than the median" less "$(get p50 "$base")" "$(get first "$base")"
ok "a copy-up is most of the time in openat()" \
	less "$(($(total '@syscall_us[257]') / 2))" "$(total @copy_up_us)"
ok "the median cycle misses the deadline of 20 ms" less 20 "$(get p50 "$base")"

echo "--- changes, one at a time"
traced --log /var/log/new.log; new=$result
ok "a log file that is not in the image: no copy-up" less "$(total @copy_up_us)" 1000
all=$(awk -F'[]: []+' '/^@syscall_us/ { s += $NF } END { print s }' /tmp/where)
ok "fsync() is now more than 80% of the time in system calls" \
	less "$((all * 8 / 10))" "$(total '@syscall_us[74]')"
ok "ext4, below overlayfs, holds that time" less "$((all * 8 / 10))" "$(total @fs_us)"
over=$(run --log /var/log/ring.log --policy overwrite); echo "$over"
ok "overwrite and fdatasync(): shorter, same durability" less "$(get p50 "$over")" "$(get p50 "$new")"
thread=$(run --log /var/log/thread.log --policy thread); echo "$thread"
ok "fsync() in a thread: the median holds the deadline" less "$(get p50 "$thread")" 20
ok "every record is in the file" sh -c "[ \$(wc -l < $root/var/log/thread.log) = 100 ]"

echo "--- the server disappears"
python3 start/gateway.py --cycles 400 --log /var/log/cut.log --policy thread > /tmp/cut.out & app=$!
sleep 2; sh $S cut; sleep 3
state=$(sed -n 's/^State:[[:space:]]*//p' /proc/$app/status)
echo "state: $state, in: $(cat /proc/$app/wchan)"; cat /proc/$app/stack
ok "the loop waits in the NFS client" grep -qE 'nfs|rpc' /proc/$app/stack
sh $S join
ok "it goes on when the server is back" timeout 60 tail --pid=$app -f /dev/null
cat /tmp/cut.out
python3 start/gateway.py --cycles 100 --log /var/log/bg.log --policy thread --share background > /tmp/bg.out & app=$!
sleep 1.5; sh $S cut
timeout 20 tail --pid=$app -f /dev/null; cat /tmp/bg.out
sh $S join; wait $app
ok "the first design stopped for the whole outage" less 2000 "$(get max "$(cat /tmp/cut.out)")"
ok "settings read in the background: the loop does not stop" less "$(get max "$(cat /tmp/bg.out)")" 1000

ok "everything can be removed" sh $S down
exit $failed
