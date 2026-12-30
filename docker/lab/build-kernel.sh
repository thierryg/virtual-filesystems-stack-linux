#!/bin/sh
# build-kernel.sh FLAVOR JOBS - build one lab kernel out of tree and install it in /out.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
flavor=$1 jobs=$2 o=/build/$1
mkdir -p "$o" "/out/opt/kernel/$flavor"
cd /src
make -s O="$o" x86_64_defconfig
(cd "$o" && /src/scripts/kconfig/merge_config.sh -m -O "$o" .config \
    /src/kernel/configs/kvm_guest.config /opt/lab/common.fragment "/opt/lab/$flavor.fragment" >/dev/null)
make -s O="$o" olddefconfig
sh /opt/lab/config-check.sh "$o/.config" /opt/lab/common.fragment "/opt/lab/$flavor.fragment"
make -s O="$o" -j"$jobs" bzImage modules >/tmp/build.log 2>&1 || { grep -nE 'error|Error' /tmp/build.log | head -20; tail -30 /tmp/build.log; exit 1; }
make -s O="$o" modules_install INSTALL_MOD_PATH=/out/usr INSTALL_MOD_STRIP=1 >/dev/null
cp "$o/arch/x86/boot/bzImage" "$o/.config" "/out/opt/kernel/$flavor/"
rel=$(make -s O="$o" kernelrelease)
make -s O="$o" run-command KBUILD_RUN_COMMAND="\$(srctree)/scripts/package/install-extmod-build /out/opt/kernel/$flavor/build"
ln -sfn "/opt/kernel/$flavor/build" "/out/usr/lib/modules/$rel/build"
# bpftrace and module BTF need the BTF of vmlinux; the full vmlinux is too large to keep
echo "$rel" > "/out/opt/kernel/$flavor/release"
