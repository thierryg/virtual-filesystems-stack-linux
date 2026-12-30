#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""app.py - the slow application of lab 15: a direct 4 KiB read, 2 ms of work, and again.

    app.py DEVICE [SECONDS]     print the read rate and latency each second
"""
import mmap
import os
import random
import sys
import time

device, seconds = sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 1e9
with open("/proc/self/comm", "w") as comm:
    comm.write("app")
fd = os.open(device, os.O_RDONLY | os.O_DIRECT)
blocks = min(os.lseek(fd, 0, os.SEEK_END), 512 << 20) // 4096
page = mmap.mmap(-1, 4096)              # direct I/O needs aligned memory
end = time.monotonic() + seconds
while time.monotonic() < end:
    second, samples = time.monotonic() + 1, []
    while time.monotonic() < second:
        start = time.perf_counter()
        os.preadv(fd, [page], random.randrange(blocks) * 4096)
        samples.append((time.perf_counter() - start) * 1000)
        time.sleep(0.002)
    samples.sort()
    print(f"{len(samples):6} reads/s   average {sum(samples) / len(samples):8.2f} ms"
          f"   p99 {samples[len(samples) * 99 // 100]:8.2f} ms", flush=True)
