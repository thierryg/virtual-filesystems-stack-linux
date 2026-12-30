#!/usr/bin/env python3
"""plot.py CSV - draw the output of dirty-pages.sh as a text graph, one row per 0.2 s.

SPDX-License-Identifier: BSD-3-Clause
"""
import csv
import sys

with open(sys.argv[1], encoding="ascii") as f:
    rows = [(float(r["seconds"]), int(r["dirty_kib"]) // 1024, int(r["writeback_kib"]) // 1024)
            for r in csv.DictReader(f)]
rows = [r for i, r in enumerate(rows) if i % 2 == 0]
top = max(max(d + w for _, d, w in rows), 1)
print(f"{'s':>4} {'dirty':>6} {'wback':>6}  MiB; D dirty, w under writeback")
for s, d, w in rows:
    print(f"{s:4.1f} {d:6d} {w:6d}  {'D' * (d * 60 // top)}{'w' * (w * 60 // top)}")
