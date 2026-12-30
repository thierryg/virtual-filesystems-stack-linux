#!/bin/sh
# trace.sh OUTDIR - record one strace log of hellofs for `cat` and one for `ls -l`.
# Each command gets a fresh mount, so that no cached entry hides a request.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
out=${1:?usage: trace.sh OUTDIR}
server=${HELLOFS:-/work/src/01-hellofs-fuse/hellofs}
m=$(mktemp -d)
trap 'fusermount3 -u -z "$m" 2>/dev/null || true; rmdir "$m" 2>/dev/null || true' EXIT
mkdir -p "$out"

record() {	# record NAME COMMAND...
	name=$1; shift
	"$server" -o who=lab16 "$m"
	strace -f -xx -s 4096 -e trace=read,splice,writev -o "$out/$name.trace" \
		-p "$(pgrep -n -x hellofs)" 2> "$out/$name.log" &
	tracer=$!
	i=0
	until grep -qs attached "$out/$name.log" || [ $i -ge 50 ]; do sleep 0.1; i=$((i + 1)); done
	"$@" > "$out/$name.out"
	fusermount3 -u "$m"
	wait $tracer || true
}

record cat cat "$m/hello"
record ls ls -l "$m"
