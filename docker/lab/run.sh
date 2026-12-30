#!/bin/sh
# run.sh - run a command in the lab VM from the host.
#
#   docker/lab/run.sh 'uname -r; lsblk'     one command; exit status is the command's
#   docker/lab/run.sh                       interactive shell (exit to power off)
#   docker/lab/run.sh -c 'make -C src'      the same command in the container, without a VM
#
# The repository is copied into /work of a throwaway container. Files written to
# /work/out come back to build/vm/$VM_NAME. The VM_* variables of vm.sh are passed on.
# Use a distinct VM_NAME for runs in parallel.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")/../.."
image=${LAB_IMAGE:-vfs-course/lab:7.4}
dest=build/vm/${VM_NAME:-last}
kvm=""
[ -w /dev/kvm ] && kvm="--device /dev/kvm"
pack() { tar cf - --exclude='*.ko' --exclude='*.o' --exclude='__pycache__' src labs docker tests; }
mode=vm
if [ "${1:-}" = -c ]; then mode=container; shift; fi
env=""
for v in VM_KERNEL VM_MEM VM_CPUS VM_DISK VM_APPEND; do
    eval "[ -z \"\${$v+x}\" ]" || env="$env -e $v"
done
if [ -z "${1:-}" ]; then
    name=vfs-lab-$$
    trap 'docker rm -f "$name" >/dev/null 2>&1' EXIT
    # shellcheck disable=SC2086
    docker run -d --name "$name" $kvm "$image" sleep infinity >/dev/null
    pack | docker exec -i "$name" tar xf - -C /work
    # shellcheck disable=SC2086
    docker exec -it $env -e VM_QEMU "$name" sh docker/lab/vm.sh
    exit
fi
rm -rf "$dest"; mkdir -p "$dest"
# shellcheck disable=SC2086
pack | docker run --rm -i $kvm $env -e VM_QEMU -e MODE=$mode "$image" sh -c '
    tar xf - && mkdir -p out && printf "%s\n" "$1" > out/cmd
    if [ "$MODE" = container ]; then
        bash out/cmd > out/run.log 2>&1 </dev/null; echo $? > out/status; : > out/dmesg.log
    else
        timeout "$2" sh docker/lab/vm.sh > out/console.log 2>&1 </dev/null || true
    fi
    tar cf - -C out .' run "$1" "${VM_TIMEOUT:-300}" | tar xf - -C "$dest"
[ ! -f "$dest/run.log" ] || cat "$dest/run.log"
if [ ! -s "$dest/status" ]; then
    echo "run.sh: the VM did not finish; end of its console:" >&2
    tail -n 25 "$dest/console.log" >&2
    exit 125
fi
if grep -E 'KASAN|BUG:|WARNING:|possible (recursive|circular)|INFO: task .* blocked|Oops' "$dest/dmesg.log" > "$dest/alerts.log"; then
    echo "run.sh: kernel alerts:" >&2; cat "$dest/alerts.log" >&2
fi
exit "$(cat "$dest/status")"
