#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""compare.py - lab 14: compare the I/O schedulers for one slow device and one load.

    compare.py [--seconds 10] [--repeat 3] [--set SCHEDULER:ATTRIBUTE=VALUE]...

For each scheduler: p50 and p99 of the reader, rate of the writer (median and spread),
and the requests that waited in the scheduler at the middle of a run. The last lines
give the justification: device, load, percentile, value, spread.

ATTRIBUTE is relative to the queue directory, for example iosched/fifo_batch.
"""
import argparse
import json
import platform
import statistics
import subprocess
import time
from pathlib import Path

DEVICE = dict(gb=8, submit_queues=1, poll_queues=0, hw_queue_depth=4, irqmode=2,
              completion_nsec=2_000_000, max_sectors=256, rotational=1)
QUEUE = Path("/sys/block/nullb0/queue")
DEBUG = Path("/sys/kernel/debug/block/nullb0")
FIO = """fio --output-format=json --direct=1 --time_based --runtime={seconds} --ramp_time=1
 --filename=/dev/nullb0 --percentile_list=50:99
 --name=reader --rw=randread --bs=4k --ioengine=psync --size=1g
 --name=writer --rw=write --bs=128k --ioengine=io_uring --iodepth=64 --size=1g --offset=1g"""


def waiting() -> str:
    """Requests that hold a scheduler tag, and requests that hold a driver tag."""
    def busy(name):
        text = (DEBUG / "hctx0" / name).read_text()
        return next((line.split("=")[1] for line in text.splitlines() if line.startswith("busy=")), "-")
    return f"{busy('sched_tags')}/{busy('tags')}"


def run(name: str, settings: dict, seconds: int) -> dict:
    (QUEUE / "scheduler").write_text("none")        # resets the tunables
    (QUEUE / "scheduler").write_text(name)
    for attribute, value in settings.items():
        (QUEUE / attribute).write_text(value)
    fio = subprocess.Popen(FIO.format(seconds=seconds).split(), stdout=subprocess.PIPE, text=True)
    time.sleep(1 + seconds / 2)
    seen = waiting()
    jobs = json.loads(fio.communicate()[0])["jobs"]
    reader = jobs[0]["read"]["clat_ns"]["percentile"]
    return dict(p50=reader["50.000000"] / 1e6, p99=reader["99.000000"] / 1e6,
                write=jobs[1]["write"]["bw_bytes"] / (1 << 20), waiting=seen)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--seconds", type=int, default=10)
    ap.add_argument("--repeat", type=int, default=3)
    ap.add_argument("--set", action="append", default=[], metavar="SCHEDULER:ATTRIBUTE=VALUE")
    opts = ap.parse_args()
    if platform.node() != "vfs-lab":
        ap.error("run this in the lab VM only: it unloads null_blk")
    settings: dict = {}
    for item in opts.set:
        name, _, rest = item.partition(":")
        attribute, _, value = rest.partition("=")
        settings.setdefault(name, {})[attribute] = value

    subprocess.run(["modprobe", "null_blk", *(f"{k}={v}" for k, v in DEVICE.items())], check=True)
    try:
        names = (QUEUE / "scheduler").read_text().replace("[", "").replace("]", "").split()
        results = {name: [] for name in names}
        for _ in range(opts.repeat):                # interleaved: A B C D, A B C D
            for name in names:
                results[name].append(run(name, settings.get(name, {}), opts.seconds))
    finally:
        subprocess.run(["modprobe", "-r", "null_blk"], check=True)

    print(f"{'scheduler':<13}{'p50 ms':>8}{'p99 ms':>8}{'spread':>8}{'write MiB/s':>13}"
          f"{'sched/driver tags in use':>27}")
    p99, spread = {}, {}
    for name, runs in results.items():
        values = [r["p99"] for r in runs]
        p99[name], spread[name] = statistics.median(values), max(values) - min(values)
        print(f"{name:<13}{statistics.median(r['p50'] for r in runs):>8.2f}{p99[name]:>8.2f}"
              f"{spread[name]:>8.2f}{statistics.median(r['write'] for r in runs):>13.1f}"
              f"{runs[-1]['waiting']:>27}")
    best = min(p99, key=p99.get)
    print(f"\nLowest reader p99: {best}, {p99[best]:.2f} ms (spread {spread[best]:.2f} ms, "
          f"{opts.repeat} runs of {opts.seconds} s)")
    print("Device: null_blk, 4 requests at a time, 2 ms each. "
          "Load: 1 synchronous reader, 1 writer at depth 64.")
    close = [n for n in names if n != best and p99[n] - p99[best] <= max(spread[n], spread[best])]
    if close:
        print(f"Not distinguishable from {best} with these runs: {', '.join(close)}")


if __name__ == "__main__":
    main()
