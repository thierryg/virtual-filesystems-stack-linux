#!/usr/bin/env python3
"""badblock.py - what an application sees when one block of its file cannot be written.

A device-mapper table maps the only block of a file to the "error" target; the rest of the
disk is healthy, so the journal of ext4 works. The page cache keeps the new data, clean, until
the memory is needed. It teaches why fsync() must not be called again after an error.
Lab VM only: erases /dev/vda.
"""
# SPDX-License-Identifier: GPL-2.0-only
import os
import re
import subprocess
import sys

DISK, NAME, MNT = "/dev/vda", "badblock", "/mnt/badblock"
os.environ["DM_DISABLE_UDEV"] = "1"
if os.uname().nodename != "vfs-lab":
    sys.exit("run this in the lab VM only")


def sh(command, **kw):
    return subprocess.run(command, shell=True, check=True, text=True, **kw)


def table(text):                # replace the table; --nolockfs: do not freeze ext4 first
    sh(f"dmsetup suspend --nolockfs {NAME} && dmsetup load {NAME} && dmsetup resume {NAME}", input=text)


def step(name, call):
    try:
        result = call()
    except OSError as e:
        result = e
    print(f"{name:22}{result}")


sectors = int(sh(f"blockdev --getsz {DISK}", capture_output=True).stdout)
healthy = f"0 {sectors} linear {DISK} 0\n"
sh(f"mkfs.ext4 -q -F {DISK}")
sh(f"dmsetup create {NAME}", input=healthy)
os.makedirs(MNT, exist_ok=True)
sh(f"mount /dev/mapper/{NAME} {MNT}")

f = os.open(f"{MNT}/data", os.O_CREAT | os.O_RDWR)
os.write(f, b"old!" * 1024)
os.fsync(f)
extents = sh(f"filefrag -v -b512 {MNT}/data", capture_output=True).stdout
s = int(re.search(r"0:\s+0\.\.\s+7:\s+(\d+)", extents).group(1))
table(f"0 {s} linear {DISK} 0\n{s} 8 error\n{s + 8} {sectors - s - 8} linear {DISK} {s + 8}\n")

step("write()", lambda: os.pwrite(f, b"new!" * 1024, 0))
step("fsync()", lambda: os.fsync(f))
step("fsync() again", lambda: os.fsync(f))
step("read()", lambda: os.pread(f, 4, 0))
table(healthy)
with open("/proc/sys/vm/drop_caches", "w") as drop:
    drop.write("3")
step("read(), cache dropped", lambda: os.pread(f, 4, 0))

os.close(f)
sh(f"umount {MNT} && dmsetup remove {NAME}")
