#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""report.py - turn the raw fio results of iobench.py into tables.

    report.py results                     print a table for each part, write PART.csv
    report.py results/vm/engines          one part only
    report.py --allow-smoke DIR           accept shortened runs (to test the tools only)

Each line of a table is one fio job of one case. A value is the median over the repetitions;
"spread" is (maximum - minimum) / median of the IOPS. Two cases that differ by less than
their spread are not different. The latency percentiles are the medians of the per-run
percentiles: percentiles of different runs cannot be averaged or merged.

CPU time per I/O is the busy time of the whole machine divided by the number of requests
that the device completed. It includes fio, so compare cases; do not read it as a
kernel cost.
"""
from __future__ import annotations

import argparse
import csv
import json
import statistics
import sys
from collections import defaultdict
from pathlib import Path

COLUMNS = ("part", "case", "job", "scheduler", "iodepth", "rw", "iops", "spread_pct", "mib_s",
           "p50_us", "p95_us", "p99_us", "p999_us", "max_us", "cpu_us_per_io", "req_kib",
           "merged_pct", "runs")


def job_metrics(record: dict, job: dict) -> dict:
    side = max(("read", "write"), key=lambda k: job[k]["io_bytes"])
    io = job[side]
    lat = io["lat_ns"]
    pct = lat.get("percentile", {})
    disk = record["result"]["disk"]
    requests = disk["reads"] + disk["writes"]
    merges = disk["read_merges"] + disk["write_merges"]
    return dict(
        iops=sum(job[k]["iops"] for k in ("read", "write")),
        mib_s=sum(job[k]["bw_bytes"] for k in ("read", "write")) / (1 << 20),
        p50_us=pct.get("50.000000", 0) / 1000, p95_us=pct.get("95.000000", 0) / 1000,
        p99_us=pct.get("99.000000", 0) / 1000, p999_us=pct.get("99.900000", 0) / 1000,
        max_us=lat["max"] / 1000,
        cpu_us_per_io=record["result"]["cpu"]["busy"] * 1e6 / requests if requests else 0,
        req_kib=(disk["read_sectors"] + disk["write_sectors"]) / 2 / requests if requests else 0,
        merged_pct=100 * merges / (requests + merges) if requests else 0)


def load_part(path: Path, allow_smoke: bool = False) -> list[dict]:
    """The table of one part: a list of rows, in the order of the first repetition."""
    groups: dict = defaultdict(list)
    first: dict = {}
    files = sorted(path.glob("*.json"), key=lambda p: json.loads(p.read_text())["system"]["date"])
    for file in files:
        record = json.loads(file.read_text())
        if record["smoke"] and not allow_smoke:
            sys.exit(f"report: {file} is a shortened test run, not a measurement")
        for job in record["fio"]["jobs"]:
            key = (record["case"]["case"], job["jobname"])
            first.setdefault(key, (record, job))
            groups[key].append(job_metrics(record, job))
    rows = []
    for key, runs in groups.items():
        record, job = first[key]
        median = {k: statistics.median(r[k] for r in runs) for k in runs[0]}
        iops = [r["iops"] for r in runs]
        spread = 100 * (max(iops) - min(iops)) / median["iops"] if median["iops"] else 0
        rows.append(dict(part=record["part"], case=key[0], job=key[1],
                         scheduler=record["case"]["scheduler"],
                         iodepth=int(record["variables"]["IODEPTH"]),
                         rw=max(("read", "write"), key=lambda k: job[k]["io_bytes"]),
                         spread_pct=spread, runs=len(runs), **median))
    return rows


def write_csv(rows: list[dict], path: Path) -> None:
    with path.open("w", newline="") as out:
        writer = csv.DictWriter(out, COLUMNS, lineterminator="\n")
        writer.writeheader()
        for row in rows:
            writer.writerow({k: round(v, 2) if isinstance(v, float) else v for k, v in row.items()})


def print_table(rows: list[dict], path: Path) -> None:
    record = json.loads(next(path.glob("*.json")).read_text())
    system, device = record["system"], record["device"]
    print(f"\n{record['part']}: {record['what']}")
    print(f"  {system['kernel']}, {system['cpus']} CPUs{', virtual machine' if system['virtual'] else ''}, "
          f"{system['fio']}, {device['name']} {device['model']}".rstrip())
    if record["model"]:
        print("  null_blk " + " ".join(f"{k}={v}" for k, v in record["model"].items()))
    print(f"  {'case':<46}{'job':<10}{'IOPS':>9}{'+/-%':>6}{'MiB/s':>8}{'p50 us':>10}{'p99 us':>10}"
          f"{'p99.9 us':>10}{'CPU us/IO':>10}{'KiB/req':>8}")
    for r in rows:
        print(f"  {r['case']:<46}{r['job']:<10}{r['iops']:>9.0f}{r['spread_pct']:>6.1f}{r['mib_s']:>8.1f}"
              f"{r['p50_us']:>10.1f}{r['p99_us']:>10.1f}{r['p999_us']:>10.1f}{r['cpu_us_per_io']:>10.2f}"
              f"{r['req_kib']:>8.1f}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("dir", type=Path)
    ap.add_argument("--allow-smoke", action="store_true")
    opts = ap.parse_args()
    parts = sorted({f.parent for f in opts.dir.rglob("*_r*.json")})
    if not parts:
        sys.exit(f"report: no result under {opts.dir}")
    for part in parts:
        rows = load_part(part, opts.allow_smoke)
        print_table(rows, part)
        write_csv(rows, part.with_suffix(".csv"))


if __name__ == "__main__":
    main()
