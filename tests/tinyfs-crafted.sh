#!/bin/sh
# tinyfs-crafted.sh fuse|kernel - use one damaged image per defect of craft.py.
# Builds and loads the implementation if the calling script has not done it.
# shellcheck disable=SC1091,SC2154,SC2015,SC2181
# SPDX-License-Identifier: GPL-2.0-only
cd /work || exit 1
. tests/tinyfs-lib.sh
# Build what the calling script has not built yet.
[ -x "$common/mkfs.tinyfs" ] && [ -x "$fuse_dir/tinyfs-fuse" ] || build fuse
[ "$1" != kernel ] || grep -qw tinyfs /proc/filesystems || build kernel
kind=$1
mkdir -p "$tmp" "$mnt"

mkimage "$tmp/base" 2M -N 64
"mount_$kind" "$tmp/base" || die "mount"
head -c 12000 /dev/urandom > "$mnt/file"
echo other > "$mnt/other"
ln -s /target "$mnt/link"
mkdir -p "$mnt/dir/sub"
unmount
python3 "$common/tinyfsck.py" -q --strict "$tmp/base" || die "the base image is not valid"

python3 tests/craft.py --list > "$tmp/list"
while read -r defect expected; do
    cp "$tmp/base" "$tmp/bad"
    python3 tests/craft.py "$tmp/bad" "$defect" || die "craft.py $defect"
    python3 "$common/tinyfsck.py" -q --strict "$tmp/bad" > "$tmp/fsck" 2>&1 \
        && fail "$defect: tinyfsck.py does not see it"
    result="mount refused"
    if "mount_$kind" "$tmp/bad" 2> "$tmp/err" && mountpoint -q "$mnt"; then
        # Read everything, then change and remove everything: errors are expected.
        {
            ls -lR "$mnt"; cat "$mnt/file" "$mnt/other"; readlink "$mnt/link"
            stat "$mnt/file" "$mnt/other" "$mnt/link" "$mnt/dir"
            ls "$mnt/dir/sub/dir"
        } > "$tmp/use" 2>&1
        result="no error"
        grep -qE 'Structure needs cleaning' "$tmp/use" && result=EUCLEAN
        {
            echo x >> "$mnt/file"; echo x > "$mnt/new"; mkdir "$mnt/dir/new"
            truncate -s 1 "$mnt/file"; mv "$mnt/other" "$mnt/dir/"; rm -rf "${mnt:?}"/*; sync
        } >> "$tmp/use" 2>&1
        unmount
    fi
    printf '%-24s %-8s %s\n' "$defect" "$expected" "$result"
    case $expected:$result in
    "mount:mount refused" | use:EUCLEAN | survive:EUCLEAN | "survive:no error") ;;
    *) fail "$defect" ;;
    esac
done < "$tmp/list"
[ "$failures" -eq 0 ]
