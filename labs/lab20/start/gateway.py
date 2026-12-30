#!/usr/bin/env python3
"""gateway.py - lab 20: the control loop of the gateway. Every cycle has a deadline.

A cycle reads the settings on the NFS share, then appends one record to the log. The program
prints the time of the first cycle, the median, the 99th percentile, the
maximum, and the missed deadlines.

  gateway.py [--cycles N] [--root DIR] [--log PATH] [--policy P] [--share S]

  --policy  every      write() and fsync() for each record (the product as delivered)
            overwrite  file of fixed size, written in advance; pwrite() and fdatasync()
            thread     a second thread calls fsync() once per second
  --share   inline      read the settings in the loop (the product as delivered)
            background  a second thread reads them; the loop uses the last known value
"""
# SPDX-License-Identifier: GPL-2.0-only
import argparse
import os
import threading
import time

DEADLINE_MS = 20
RECORD = 128                    # bytes, fixed: one record is easy to check after a crash
PREALLOC = 1 << 20

p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument("--cycles", type=int, default=100)
p.add_argument("--root", default="/mnt/gw/root")
p.add_argument("--log", default="/var/log/gateway.log")
p.add_argument("--policy", choices=("every", "overwrite", "thread"), default="every")
p.add_argument("--share", choices=("inline", "background"), default="inline")
a = p.parse_args()
settings = {}


def name(text):                 # the name that ps, pgrep, and bpftrace show
    with open("/proc/thread-self/comm", "w") as f:
        f.write(text)


def read_settings():
    with open(a.root + "/srv/share/gateway.conf") as f:
        settings.update(line.strip().split("=") for line in f)


def every_second(what, comm):
    def loop():
        name(comm)
        while True:
            time.sleep(1)
            what()
    threading.Thread(target=loop, daemon=True).start()


class Log:
    def __init__(self):
        flags = os.O_WRONLY | os.O_CREAT
        self.pos = 0
        if a.policy != "overwrite":
            flags |= os.O_APPEND
        self.fd = os.open(a.root + a.log, flags, 0o640)
        if a.policy == "overwrite":     # real zeros: no block allocation, no size change later
            os.pwrite(self.fd, bytes(PREALLOC), 0)
            os.fsync(self.fd)
        if a.policy == "thread":
            every_second(lambda: os.fsync(self.fd), "gw-log")

    def append(self, text):
        data = f"{time.time():.3f} {text}".ljust(RECORD - 1).encode() + b"\n"
        if a.policy == "overwrite":
            os.pwrite(self.fd, data, self.pos)
            self.pos = (self.pos + RECORD) % PREALLOC
            os.fdatasync(self.fd)
        else:
            os.write(self.fd, data)
            if a.policy == "every":
                os.fsync(self.fd)


name("gateway")
if a.share == "background":
    read_settings()
    every_second(read_settings, "gw-share")
log, times = None, []
for n in range(a.cycles):
    start = time.monotonic()
    log = log or Log()
    if a.share == "inline":
        read_settings()
    log.append(f"cycle {n}")
    ms = (time.monotonic() - start) * 1000
    times.append(ms)
    time.sleep(max(0, int(settings["period_ms"]) - ms) / 1000)

rest = sorted(times[1:])
print(f"policy={a.policy} share={a.share} first={times[0]:.1f} "
      f"p50={rest[len(rest) // 2]:.2f} p99={rest[int(len(rest) * .99)]:.2f} "
      f"max={rest[-1]:.1f} ms "
      f"missed={sum(t > DEADLINE_MS for t in times)}/{len(times)}")
