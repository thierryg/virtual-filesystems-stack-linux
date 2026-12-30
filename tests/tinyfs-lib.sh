# SPDX-License-Identifier: GPL-2.0-only
# shellcheck shell=sh
# tinyfs-lib.sh - functions shared by the tinyfs tests. Source it from /work as root, in the
# lab VM. TINYFS_FUSE and TINYFS_MODULE select other builds, for the labs.
here=/work
common=$here/src/04-tinyfs-common
fuse_dir=${TINYFS_FUSE:-$here/src/05-tinyfs-fuse}
module_dir=${TINYFS_MODULE:-$here/src/07-tinyfs-kernel/step4}
tmp=/tmp/tinyfs
mnt=/mnt/tinyfs
ref=/mnt/ref
failures=0

step() { echo "== $*"; }
fail() { echo "FAIL: $*"; failures=$((failures + 1)); }
die() { echo "FAIL: $*"; exit 1; }
finish() {
    if [ "$failures" -ne 0 ]; then echo "$failures failures"; exit 1; fi
    echo "PASS: $*"
}

build() {
    make -s -C "$common" || die "mkfs.tinyfs does not build"
    case " $* " in *" fuse "*)
        make -s -C "$fuse_dir" || die "tinyfs-fuse does not build"
        modprobe fuse 2>/dev/null || true ;;
    esac
    case " $* " in *" kernel "*)
        make -s -C "$module_dir" > "$tmp.build" 2>&1 || { cat "$tmp.build"; die "the module does not build"; }
        if grep -E ':[0-9]+: (warning|note)' "$tmp.build"; then fail "the module builds with warnings"; fi
        insmod "$module_dir/tinyfs.ko" || die "insmod" ;;
    esac
    mkdir -p "$tmp" "$mnt" "$ref"
}

mkimage() {                             # mkimage FILE SIZE [mkfs options]
    _img=$1 _size=$2; shift 2
    rm -f "$_img"
    "$common/mkfs.tinyfs" -q -s "$_size" "$@" "$_img" || die "mkfs"
}

mount_fuse() { "$fuse_dir/tinyfs-fuse" "$1" "$mnt" ${2:+-o "$2"}; }

mount_kernel() { mount -t tinyfs -o "loop${2:+,$2}" "$1" "$mnt"; }

unmount() {
    umount "$mnt" || die "umount"
    # The FUSE server writes the clean flag after the unmount: wait until it has left.
    _n=0
    while pgrep -x tinyfs-fuse > /dev/null; do
        sleep 0.1; _n=$((_n + 1)); [ $_n -lt 300 ] || die "the FUSE server does not stop"
    done
}

fsck() { python3 "$common/tinyfsck.py" --strict "$1" || fail "tinyfsck.py: $1"; }

# The kernel must stay silent, whatever the test did.
check_dmesg() {
    if dmesg | grep -E 'KASAN|BUG:|WARNING:|possible (recursive|circular)|INFO: task .* blocked|Oops'; then
        fail "the kernel log contains alerts"
    fi
}
