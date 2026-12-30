#!/bin/sh
# propagation.sh - who sees a mount: the host, the child namespace, or both?
# Complete the four TODO lines, then run it as root in the lab VM.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
base=/mnt/prop
mkdir -p $base
mount -t tmpfs base $base
mount --make-private $base

for kind in shared slave private; do
    mkdir $base/$kind
    mount -t tmpfs "$kind" $base/$kind
    mkdir $base/$kind/from-host $base/$kind/from-child
done

# TODO 1: give $base/shared and $base/slave the propagation type "shared",
#         and $base/private the type "private".

# A second mount namespace. "unchanged" keeps the propagation types: without this
# option, unshare(1) makes every mount of the new namespace private.
unshare --mount --propagation unchanged sleep 300 &
child=$!
trap 'kill $child; umount -R $base' EXIT
while [ "$(readlink /proc/$child/ns/mnt)" = "$(readlink /proc/self/ns/mnt)" ]; do sleep 0.1; done

# TODO 2: in the child namespace (nsenter -t $child -m ...), turn $base/slave into a slave.

for kind in shared slave private; do
    :
    # TODO 3: from the host, mount a tmpfs on $base/$kind/from-host
    # TODO 4: from the child, mount a tmpfs on $base/$kind/from-child
done

seen() { grep -q " $2 " "/proc/$1/mountinfo" && echo yes || echo no; }
for kind in shared slave private; do
    echo "$kind: host-to-child=$(seen $child $base/$kind/from-host)" \
         "child-to-host=$(seen self $base/$kind/from-child)"
done
