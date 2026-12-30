#!/bin/sh
# hard-mounts.sh - mounts with names that break naive parsers. Run as root in the VM.
# SPDX-License-Identifier: GPL-2.0-only
base=/mnt/hard
mkdir -p $base
mount -t tmpfs base $base
mount --make-private $base
tab=$(printf '\t')
newline='
'
for name in 'two words' "a${tab}tab" "a${newline}newline" 'back\slash' 'has#hash' 'a - b' '\040'; do
    mkdir -p "$base/$name"
    mount -t tmpfs "src $name" "$base/$name"
done
mkdir $base/empty $base/bind $base/slave $base/unbindable
# An empty source leaves two spaces in a row in mountinfo.
src/09-mount-api/newmount -t tmpfs '' $base/empty
# The root field (4) is not "/" for a bind mount of a directory.
mkdir "$base/two words/sub dir"
mount --bind "$base/two words/sub dir" $base/bind
# Two optional fields: shared:N and master:M
mount --make-shared "$base/two words"
mount --bind "$base/two words" $base/slave
mount --make-slave $base/slave
mount --make-shared $base/slave
mount -t tmpfs unbindable $base/unbindable
mount --make-unbindable $base/unbindable
