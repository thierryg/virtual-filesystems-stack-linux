#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""iobench.py - run a campaign of fio measurements, one raw JSON file per run.

    iobench.py list [--campaign vm]              parts, number of runs, duration
    iobench.py run -o OUT PART...                run parts ("all" for every part)
    iobench.py run -o OUT --campaign hardware --dev /dev/sdb --destroy /dev/sdb latency

What it teaches: a benchmark is more than fio. The runner

  * records the state of the system and of every queue attribute with each result;
  * sets one thing at a time and restores it;
  * interleaves the repetitions (A B C, A B C), so a slow drift of the machine
    does not look like a difference between A and C;
  * refuses to write to a device that is in use, or that was not named twice;
  * keeps the raw fio output. report.py computes the tables from it.

It needs root, fio, and Python 3.10. --runtime, --ramp, and --repeat shorten a run; the
results are then marked "smoke" and report.py refuses to use them.
"""
from __future__ import annotations

import argparse
import itertools
import json
import os
import platform
import re
import subprocess
import sys
import time
from pathlib import Path

from campaigns import CAMPAIGNS, MODELS

HERE = Path(__file__).resolve().parent
DEFAULTS = dict(IODEPTH=1, NUMJOBS=1, DIRECT=1, INVALIDATE=1, FIXEDBUFS=0, FIXEDFILES=0,
                SQPOLL=0, IOPOLL=0, FSYNC=0, FDATASYNC=0, HIGH_CLASS=2, HIGH_LEVEL=4,
                LOW_CLASS=2, LOW_LEVEL=4)


def die(message: str):
    sys.exit(f"iobench: {message}")


def read(path) -> str:
    try:
        return Path(path).read_text().strip()
    except OSError:
        return ""


def sh(*argv, **kw) -> str:
    done = subprocess.run([str(a) for a in argv], text=True, capture_output=True, **kw)
    if done.returncode:
        die(f"{' '.join(map(str, argv))}: exit {done.returncode}\n{done.stdout}{done.stderr}")
    return done.stdout


# --- System description ----------------------------------------------------------
def system_info() -> dict:
    cpuinfo = read("/proc/cpuinfo")
    model = re.search(r"^model name\s*: (.*)$", cpuinfo, re.M)
    return dict(
        date=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        kernel=platform.release(), version=platform.version(), machine=platform.machine(),
        cmdline=read("/proc/cmdline"), cpus=os.cpu_count(), cpu=model[1] if model else "",
        virtual=" hypervisor" in cpuinfo,
        governor=read("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor") or "none",
        clocksource=read("/sys/devices/system/clocksource/clocksource0/current_clocksource"),
        memory_kb=int(re.search(r"MemTotal:\s+(\d+)", read("/proc/meminfo"))[1]),
        fio=sh("fio", "--version").strip())


def device_info(dev: str) -> dict:
    base = Path("/sys/block") / os.path.basename(dev)
    return dict(name=dev, model=read(base / "device/model"),
                firmware=read(base / "device/firmware_rev") or read(base / "device/rev"),
                sectors=int(read(base / "size") or 0),
                hw_queues=len(list((base / "mq").glob("*"))))


def queue_state(dev: str) -> dict:
    queue = Path("/sys/block") / os.path.basename(dev) / "queue"
    state = {f.name: read(f) for f in sorted(queue.iterdir()) if f.is_file()}
    state.update({f"iosched/{f.name}": read(f) for f in sorted(queue.glob("iosched/*"))})
    return state


def cpu_times() -> dict:
    """Seconds since boot, summed over all CPUs. "iowait" is idle time."""
    fields = [int(x) / os.sysconf("SC_CLK_TCK") for x in read("/proc/stat").split("\n")[0].split()[1:]]
    user, nice, system, idle, iowait, irq, softirq, steal = fields[:8]
    return dict(busy=user + nice + system + irq + softirq, idle=idle + iowait, steal=steal)


def disk_stats(dev: str) -> dict:
    names = ("reads", "read_merges", "read_sectors", "read_ms", "writes", "write_merges",
             "write_sectors", "write_ms", "inflight", "io_ms", "weighted_ms")
    return dict(zip(names, map(int, read(f"/sys/block/{os.path.basename(dev)}/stat").split())))


def delta(after: dict, before: dict) -> dict:
    return {k: round(after[k] - before[k], 3) for k in after}


# --- Devices ---------------------------------------------------------------------
def check_free(dev: str) -> None:
    """Stop when anything uses the device: mounts, swap, partitions, dm, md, LVM."""
    if not re.fullmatch(r"/dev/\w+", dev) or not Path("/sys/block", os.path.basename(dev)).is_dir():
        die(f"{dev} is not a whole block device")
    tree = json.loads(sh("lsblk", "-J", "-o", "NAME,TYPE,MOUNTPOINTS,FSTYPE", dev))["blockdevices"][0]
    if tree.get("children"):
        die(f"{dev} has partitions or holders: {[c['name'] for c in tree['children']]}")
    if any(tree.get("mountpoints") or []):
        die(f"{dev} is in use: {tree['mountpoints']}")


class Device:
    """The device under test: created, checked, or formatted for one part."""
    def __init__(self, part: dict, opts):
        self.model, self.mount, spec = None, None, part["device"]
        if spec in MODELS:
            self.model = dict(gb=8, bs=512, nr_devices=1) | MODELS[spec]
            subprocess.run(["modprobe", "-r", "null_blk"], check=False, capture_output=True)
            sh("modprobe", "null_blk", *(f"{k}={v}" for k, v in self.model.items()))
            self.path = "/dev/nullb0"
        else:
            self.path = spec or opts.dev or die("this campaign needs --dev")
            check_free(self.path)
            if part.get("writes") and opts.destroy != self.path and not opts.lab:
                die(f"this part overwrites {self.path}: repeat its name with --destroy")
        self.target = self.path
        if part.get("fs"):
            sh("mkfs." + part["fs"], "-q", "-F", self.path)
            self.mount = "/run/iobench"
            os.makedirs(self.mount, exist_ok=True)
            sh("mount", self.path, self.mount)
            self.target = self.mount + "/data"
        # One gibibyte per job is enough for the models: they have no cache of their own.
        limit = int(read(f"/sys/block/{os.path.basename(self.path)}/size")) * 512 // 2
        self.span = min(limit, opts.span << 20) // (1 << 20) * (1 << 20)
        if part.get("prefill"):
            sh("fio", "--name=prefill", f"--filename={self.path}", "--rw=write", "--bs=1m",
               f"--size={self.span}", "--direct=1", "--ioengine=io_uring", "--iodepth=8",
               "--output=/dev/null")

    def write(self, attribute: str, value) -> None:
        path = Path("/sys/block", os.path.basename(self.path), "queue", attribute)
        try:
            path.write_text(str(value))
        except OSError as err:
            die(f"echo {value} > {path}: {err.strerror}")

    def close(self) -> None:
        if self.mount:
            sh("umount", self.mount)
        if self.model:
            sh("modprobe", "-r", "null_blk")


# --- Runs ------------------------------------------------------------------------
def expand(part: dict) -> list[dict]:
    """The cases of a part: product of the axes, times the case families."""
    axes = part["matrix"]
    out = []
    for family in part["cases"]:
        for values in itertools.product(*axes.values()):
            case = dict(family) | dict(zip(axes, values))
            label = [case["scheduler"], case.get("id", case["job"])]
            label += [f"{k.split(':')[-1].lower()}-{v}" for k, v in zip(axes, values)
                      if k not in ("scheduler", "job")]
            case["case"] = "_".join(label)
            out.append(case)
    return out


def run_case(case: dict, dev: Device, runtime: int, ramp: int) -> dict:
    # Writing "none" first gives the scheduler back its default tunables.
    dev.write("scheduler", "none")
    dev.write("scheduler", case["scheduler"])
    saved = {}
    for key, value in case.items():
        kind, _, name = key.partition(":")
        if kind == "queue":
            saved[name] = read(f"/sys/block/{os.path.basename(dev.path)}/queue/{name}")
            dev.write(name, value)
        elif kind == "iosched":
            dev.write(f"iosched/{name}", value)
    state = queue_state(dev.path)
    variables = DEFAULTS | {k: v for k, v in case.items() if k.isupper()}
    variables |= dict(DEV=dev.target, SPAN=dev.span, RUNTIME=runtime, RAMP=ramp)
    if case.get("drop"):
        os.sync()
        Path("/proc/sys/vm/drop_caches").write_text("3")
    holder = None
    if case.get("warm"):
        # The kernel drops the page cache of a block device at its last close: keep it open.
        holder = open(dev.target, "rb", buffering=0)
        for _ in range(dev.span >> 20):
            holder.read(1 << 20)
        variables["INVALIDATE"] = 0
    cpu, disk, start = cpu_times(), disk_stats(dev.path), time.monotonic()
    raw = subprocess.run(["fio", "--output-format=json", HERE / "jobs" / f"{case['job']}.fio"],
                         env=os.environ | {k: str(v) for k, v in variables.items()},
                         cwd=HERE / "jobs", text=True, capture_output=True)
    wall = time.monotonic() - start
    if holder:
        holder.close()
    result = dict(wall_s=round(wall, 3), cpu=delta(cpu_times(), cpu),
                  disk=delta(disk_stats(dev.path), disk))
    if raw.returncode:
        die(f"fio failed ({raw.returncode}) for {case['case']}:\n{raw.stderr}")
    os.sync()                       # the next run must not pay for the dirty pages of this one
    for name, value in saved.items():
        dev.write(name, value)
    fio = json.loads(raw.stdout[raw.stdout.index("{"):])
    if any(job["error"] for job in fio["jobs"]):
        die(f"fio reports an I/O error for {case['case']}")
    return dict(case=case, variables=variables, queue=state, result=result, fio=fio,
                fio_messages=raw.stderr.strip())


def set_sysctl(values: dict) -> dict:
    old = {}
    for name, value in values.items():
        path = Path("/proc/sys", *name.split("."))
        old[name] = path.read_text().strip()
        path.write_text(str(value))
    return old


def run_part(name: str, part: dict, opts, info: dict) -> None:
    runtime = opts.runtime or part["runtime"]
    ramp = part["ramp"] if opts.ramp is None else opts.ramp
    repeat = opts.repeat or part["repeat"]
    smoke = (runtime, ramp, repeat) != (part["runtime"], part["ramp"], part["repeat"])
    cases = expand(part)
    print(f"== {name}: {part['what']}\n   {len(cases)} cases x {repeat} x {runtime}+{ramp} s",
          flush=True)
    out = Path(opts.out) / opts.campaign / name
    out.mkdir(parents=True, exist_ok=True)
    for stale in out.glob("*.json"):
        stale.unlink()
    # The ratio form of a dirty limit reads 0 while the byte form is set, so restore ratios.
    ratios = {n: read("/proc/sys/vm/" + n) for n in ("dirty_ratio", "dirty_background_ratio")}
    old = set_sysctl(part.get("sysctl", {}))
    dev = Device(part, opts)
    try:
        for rep in range(1, repeat + 1):
            for case in cases:
                record = run_case(case, dev, runtime, ramp)
                record |= dict(part=name, campaign=opts.campaign, what=part["what"], rep=rep,
                               smoke=smoke, system=info, model=dev.model,
                               device=device_info(dev.path))
                (out / f"{case['case']}_r{rep}.json").write_text(
                    json.dumps(record, separators=(",", ":"), sort_keys=True) + "\n")
                jobs = record["fio"]["jobs"]
                print(f"   r{rep} {case['case']:<44} " + "  ".join(
                    f"{j['jobname']} {j['read']['iops'] + j['write']['iops']:.0f} IOPS" for j in jobs),
                    flush=True)
    finally:
        dev.close()
        set_sysctl({k: v for k, v in old.items() if v != "0"})
        if part.get("sysctl"):
            set_sysctl({"vm." + k: v for k, v in ratios.items() if v != "0"})


def seconds(part: dict) -> int:
    return len(expand(part)) * part["repeat"] * (part["runtime"] + part["ramp"])


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    for command in ("list", "run"):
        p = sub.add_parser(command)
        p.add_argument("--campaign", choices=CAMPAIGNS, default="vm")
        if command == "list":
            continue
        p.add_argument("parts", nargs="+", metavar="PART")
        p.add_argument("-o", "--out", required=True, help="results directory")
        p.add_argument("--dev", help="block device under test (hardware campaign)")
        p.add_argument("--destroy", metavar="DEV", help="confirm that DEV can be overwritten")
        p.add_argument("--lab", action="store_true", help="lab VM: its test disks are disposable")
        p.add_argument("--runtime", type=int)
        p.add_argument("--ramp", type=int)
        p.add_argument("--repeat", type=int)
        p.add_argument("--span", type=int, default=1024, metavar="MIB", help="size of each job's area")
    opts = ap.parse_args()
    parts = CAMPAIGNS[opts.campaign]
    if opts.command == "list":
        for name, part in parts.items():
            print(f"{name:<30}{len(expand(part)) * part['repeat']:>5} runs {seconds(part) / 60:>7.1f} min"
                  f"  {part['what']}")
        print(f"{'total':<30}{'':>10} {sum(map(seconds, parts.values())) / 60:>7.1f} min")
        return
    if os.geteuid():
        die("run as root, in the lab VM or on a test machine")
    if opts.lab and not Path("/work/docker/lab/init.sh").exists():
        die("--lab is only for the lab VM")
    names = list(parts) if opts.parts == ["all"] else opts.parts
    if unknown := set(names) - set(parts):
        die(f"unknown part: {', '.join(sorted(unknown))}")
    info = system_info()
    for name in names:
        run_part(name, parts[name], opts, info)


if __name__ == "__main__":
    main()
