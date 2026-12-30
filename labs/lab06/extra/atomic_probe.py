#!/usr/bin/env python3
"""atomic_probe.py - what statx() reports for STATX_WRITE_ATOMIC on several filesystems.

Run as root in the lab VM only: it formats the device given as the first argument.
SPDX-License-Identifier: BSD-3-Clause
"""
import ctypes
import os
import struct
import subprocess
import sys

AT_FDCWD, STATX_WRITE_ATOMIC = -100, 0x10000
MNT = "/mnt/probe"
libc = ctypes.CDLL(None, use_errno=True)


def probe(path):
    buf = ctypes.create_string_buffer(256)
    if libc.statx(AT_FDCWD, path.encode(), 0, 0x7ff | STATX_WRITE_ATOMIC, buf):
        return os.strerror(ctypes.get_errno())
    mask = struct.unpack_from("I", buf, 0)[0]
    lo, hi, segments = struct.unpack_from("III", buf, 0xa8)
    if not mask & STATX_WRITE_ATOMIC:
        return "not reported"
    return f"unit_min={lo} unit_max={hi} segments_max={segments}"


dev = sys.argv[1]
os.makedirs(MNT, exist_ok=True)
print(f"{os.uname().release} {dev}")
print(f"{'device':22} {probe(dev)}")
for name, cmd in (
        ("ext4", ["mkfs.ext4", "-qF"]),
        ("ext4 bigalloc 64K", ["mkfs.ext4", "-qF", "-O", "bigalloc", "-C", "65536"]),
        ("xfs reflink=1", ["mkfs.xfs", "-qf", "-m", "reflink=1"]),
        ("xfs reflink=0", ["mkfs.xfs", "-qf", "-m", "reflink=0,rmapbt=0"]),
        ("btrfs", ["mkfs.btrfs", "-qf"]),
        ("f2fs", ["mkfs.f2fs", "-qf"])):
    r = subprocess.run([*cmd, dev], capture_output=True, text=True)
    if r.returncode:
        print(f"{name:22} mkfs failed: {r.stderr.strip()[-120:]}")
        continue
    subprocess.run(["mount", dev, MNT], check=True)
    with open(f"{MNT}/f", "wb") as f:
        f.write(b"x" * 65536)
        os.fsync(f.fileno())
    print(f"{name:22} {probe(f'{MNT}/f')}")
    subprocess.run(["umount", MNT], check=True)
