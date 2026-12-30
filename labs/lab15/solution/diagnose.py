#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""diagnose.py [SECONDS] - run layers.bt and name the layer that holds the time.

The rules are the ones that you apply by hand to the output of layers.bt.
"""
import re
import subprocess
import sys
from pathlib import Path

seconds = sys.argv[1] if len(sys.argv) > 1 else "5"
script = Path(__file__).with_name("layers.bt").read_text()
out = subprocess.run(["bpftrace", "-e", script + f"interval:s:{seconds} {{ exit(); }}"],
                     text=True, capture_output=True, check=True).stdout
print(out.strip())
time = {(k, f"{a}:{b}"): int(v) for k, a, b, v in
        re.findall(r"@us\[(\w+), (\d+), (\d+)\]: (\d+)", out)}


def worst(kind: str) -> tuple[int, str]:
    return max(((v, dev) for (k, dev), v in time.items() if k == kind), default=(0, "-"))


syscall = worst("syscall")[0]
if not syscall:
    sys.exit("diagnose: no read from the application")
bio, bio_dev = worst("bio")
issue, issue_dev = worst("bio_issue")
device, device_dev = worst("device")
# Only stacked devices complete bios themselves; elsewhere, add the two parts of the request.
if max(bio, issue + device) < syscall / 2:
    verdict = "above the block layer: the bio does not exist yet, or a cgroup limit holds it"
elif device > syscall / 2 and device > issue:
    verdict = f"device {device_dev}: long between issue and complete"
elif issue > syscall / 2:
    verdict = f"block queue of {issue_dev}: long before the driver"
else:
    verdict = f"stacked device {bio_dev}: its bio is slow, the requests below are fast"
print(f"verdict: {verdict}")
