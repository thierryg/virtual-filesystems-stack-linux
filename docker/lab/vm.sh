#!/bin/sh
# vm.sh - boot a lab kernel in QEMU, inside the lab container.
#
# The container's root file system is the guest's root, shared over 9p. The guest
# runs /work/out/cmd, or a shell when that file is absent.
#
#   VM_KERNEL         debug (KASAN, lockdep; default) or perf (benchmarks)
#   VM_MEM, VM_CPUS   memory and CPUs (2G, 4)
#   VM_DISK           size of each test disk (2G, sparse)
#   VM_APPEND         extra kernel parameters
#   VM_QEMU           extra QEMU arguments
#
# Test disks, all empty: vda virtio-blk, nvme0n1 NVMe, sda SCSI disk that reports 7200 rpm.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
out=/work/out
mkdir -p "$out" /disks
accel="-accel tcg -cpu max"
[ -w /dev/kvm ] && accel="-accel kvm -cpu host"
cpus=${VM_CPUS:-4}
for d in vda nvme sda; do truncate -s "${VM_DISK:-2G}" "/disks/$d.raw"; done
# shellcheck disable=SC2086
exec qemu-system-x86_64 -M q35 $accel -m "${VM_MEM:-2G}" -smp "$cpus" \
    -nodefaults -no-reboot -display none -serial mon:stdio \
    -kernel "/opt/kernel/${VM_KERNEL:-debug}/bzImage" \
    -append "console=ttyS0 quiet root=root0 rootfstype=9p rootflags=trans=virtio,version=9p2000.L,msize=262144,cache=loose rw init=/work/docker/lab/init.sh panic=-1 ${VM_APPEND:-}" \
    -fsdev local,id=root0,path=/,security_model=none,multidevs=remap \
    -device virtio-9p-pci,fsdev=root0,mount_tag=root0 \
    -drive "file=/disks/vda.raw,if=none,id=d0,format=raw,cache=none,aio=threads,discard=unmap" \
    -device "virtio-blk-pci,drive=d0,num-queues=$cpus,serial=LABVIRTIO" \
    -drive "file=/disks/nvme.raw,if=none,id=d1,format=raw,cache=none,aio=threads,discard=unmap" \
    -device "nvme,drive=d1,serial=LABNVME,max_ioqpairs=$cpus" \
    -device virtio-scsi-pci,id=scsi0,num_queues=1 \
    -drive "file=/disks/sda.raw,if=none,id=d2,format=raw,cache=none,aio=threads,discard=unmap" \
    -device scsi-hd,drive=d2,bus=scsi0.0,rotation_rate=7200,serial=LABHDD \
    -netdev user,id=n0,restrict=on -device virtio-net-pci,netdev=n0 ${VM_QEMU:-}
