#!/usr/bin/env python3
"""failnth.py - make each memory allocation of one system call fail, one after the other.

Writing N to /proc/thread-self/fail-nth makes the Nth call that can fail do so. Reading 0 back
means that the fault was injected; another value means that the call made fewer allocations.
The rule for each run: an error and no file, or no error and a file.
Lab VM only, with the memofs module of labs/lab19/solution, already built.
"""
# SPDX-License-Identifier: GPL-2.0-only
import errno
import os
import subprocess
import sys

MNT = "/mnt/failnth"
MODULE = os.path.dirname(os.path.abspath(__file__)) + "/../solution/memofs.ko"
if os.uname().nodename != "vfs-lab":
    sys.exit("run this in the lab VM only")

subprocess.run(["insmod", MODULE], check=True)
os.makedirs(MNT, exist_ok=True)
subprocess.run(["mount", "-t", "memofs", "none", MNT], check=True)
for name, value in (("ignore-gfp-wait", "N"), ("verbose", "0")):
    with open(f"/sys/kernel/debug/failslab/{name}", "w") as knob:
        knob.write(value)       # also fail the allocations that may sleep

path, bad = MNT + "/new", 0
nth = os.open("/proc/thread-self/fail-nth", os.O_RDWR)
for n in range(1, 100):
    os.write(nth, str(n).encode())
    fd, result = -1, "success"
    try:
        fd = os.open(path, os.O_CREAT | os.O_WRONLY)
    except OSError as e:
        result = errno.errorcode[e.errno]
    injected = os.pread(nth, 16, 0).strip() == b"0"
    os.write(nth, b"0")
    exists = os.path.exists(path)
    if not injected:
        break
    bad += (fd >= 0) != exists
    print(f"fault {n:2}: open() = {result:8} file exists: {exists}")
    if fd >= 0:
        os.close(fd)
        os.unlink(path)
print(f"{n - 1} faults, {bad} inconsistent results")
if fd >= 0:
    os.close(fd)
subprocess.run(f"umount {MNT} && rmmod memofs", shell=True, check=True)
sys.exit(bad != 0)
