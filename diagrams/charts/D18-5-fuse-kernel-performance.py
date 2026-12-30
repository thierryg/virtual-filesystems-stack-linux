# SPDX-License-Identifier: GPL-2.0-only
"""D18-5: throughput of tinyfs in FUSE, relative to the kernel module (results/tinyfs/)."""
import json
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/10-io-bench"))
import charts  # noqa: E402
from charts import plt  # noqa: E402

RESULTS = charts.ROOT / "results" / "tinyfs"
# label, file, how to read a value, unit of the kernel's absolute value
WORKLOADS = [
    ("sequential write, then fsync", "seqwrite", lambda j: fio(j, "write", "bw") / 1024, "MiB/s"),
    ("sequential read, cold cache", "seqread", lambda j: fio(j, "read", "bw") / 1024, "MiB/s"),
    ("4 KiB random read, cached", "cachedread", lambda j: fio(j, "read", "iops") / 1000, "k reads/s"),
    ("4 KiB write + fsync each", "fsync4k", lambda j: fio(j, "write", "iops"), "writes/s"),
    ("create empty files", "meta", lambda j: j["create"] / 1000, "k files/s"),
    ("stat, cold cache", "meta", lambda j: j["stat_cold"] / 1000, "k files/s"),
    ("stat, warm cache", "meta", lambda j: j["stat_warm"] / 1000, "k files/s"),
    ("unlink", "meta", lambda j: j["unlink"] / 1000, "k files/s"),
]
SERIES = [("fuse-default", "FUSE, default options", "#257de0"),
          ("fuse-cache", "FUSE, long timeouts, keep_cache, writeback", "#f47230")]


def fio(data, side, key):
    return data["jobs"][0][side][key]


def values(config, name, get):
    return [get(json.loads(p.read_text())) for p in sorted(RESULTS.glob(f"{config}-{name}-[0-9]*.json"))]


if not (RESULTS / "system.json").exists():
    charts.pending(__file__, "FUSE and kernel versions of tinyfs", ["(see src/07-tinyfs-kernel/bench.sh)"])
system = json.loads((RESULTS / "system.json").read_text())

fig, ax = plt.subplots(figsize=(12, 5.6), layout="constrained")
ticks = []
for row, (label, name, get, unit) in enumerate(WORKLOADS):
    base = statistics.median(values("kernel", name, get))
    ticks.append(f"{label}\n(kernel: {base:,.3g} {unit})" if base < 1000 else f"{label}\n(kernel: {base:,.0f} {unit})")
    print(f"{label}: kernel {base:.4g} {unit}", end="")
    for i, (config, _, color) in enumerate(SERIES):
        runs = [100 * v / base for v in values(config, name, get)]
        mid, y = statistics.median(runs), row + (i - 0.5) * 0.36
        ax.barh(y, mid, height=0.32, color=color)
        ax.plot([min(runs), max(runs)], [y, y], color=charts.INK, linewidth=1.5)
        ax.text(max(runs + [mid]) + 1.5, y, f"{mid:.0f} %", va="center", fontsize=13, zorder=5,
                bbox=dict(facecolor="white", edgecolor="none", pad=1))
        print(f", {config} {mid:.0f} % ({min(runs):.0f} to {max(runs):.0f})", end="")
    print()
ax.axvline(100, color=charts.INK, linewidth=1.5, linestyle="--")
ax.set_yticks(range(len(WORKLOADS)), ticks, fontsize=12)
ax.invert_yaxis()
ax.set_ylim(len(WORKLOADS) - 0.4, -0.75)
ax.text(100, -0.52, "kernel module = 100 %", ha="center", va="center", fontsize=13,
        bbox={"facecolor": "white", "edgecolor": "none", "pad": 1})
ax.set_xlim(left=0)
ax.grid(axis="y", visible=False)
ax.set_xlabel(f"Throughput relative to the kernel module: median, line = min to max of {system['runs']} runs. "
              "Virtual machine data", fontsize=13)
handles = [plt.Rectangle((0, 0), 1, 1, color=c) for _, _, c in SERIES]
fig.legend(handles, [s[1] for s in SERIES], loc="outside upper center", ncols=2)
charts.save(fig, __file__)
