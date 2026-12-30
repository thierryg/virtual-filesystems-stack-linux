#!/bin/sh
# propagation.sh - who sees a mount: the host, the child namespace, or both?
# Run it as root in the lab VM.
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

mount --make-shared $base/shared
mount --make-shared $base/slave
mount --make-private $base/private

# A second mount namespace. "unchanged" keeps the propagation types: without this
# option, unshare(1) makes every mount of the new namespace private.
unshare --mount --propagation unchanged sleep 300 &
child=$!
trap 'kill $child; umount -R $base' EXIT
while [ "$(readlink /proc/$child/ns/mnt)" = "$(readlink /proc/self/ns/mnt)" ]; do sleep 0.1; done

# In the child, $base/slave is a peer of the host mount until this line.
nsenter -t $child -m mount --make-slave $base/slave

for kind in shared slave private; do
    mount -t tmpfs host $base/$kind/from-host
    nsenter -t $child -m mount -t tmpfs child $base/$kind/from-child
done

seen() { grep -q " $2 " "/proc/$1/mountinfo" && echo yes || echo no; }
for kind in shared slave private; do
    echo "$kind: host-to-child=$(seen $child $base/$kind/from-host)" \
         "child-to-host=$(seen self $base/$kind/from-child)"
done
