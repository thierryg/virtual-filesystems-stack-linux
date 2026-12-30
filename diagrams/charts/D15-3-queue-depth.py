# SPDX-License-Identifier: GPL-2.0-only
"""D15-3: request rate and latency against queue depth: the saturation knee."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/10-io-bench"))
import charts  # noqa: E402
from charts import plt  # noqa: E402

PARTS = [f"depth-{name}" for name in charts.SCHEDULERS]
tables = [charts.table(part) for part in PARTS]
if None in tables:
    charts.pending(__file__, "IOPS and p99 latency against queue depth", PARTS)

fig, axes = plt.subplots(1, 2, layout="constrained")
for (name, (color, marker)), rows in zip(charts.SCHEDULERS.items(), tables):
    rows = sorted(rows, key=lambda r: r["iodepth"])
    depth = [r["iodepth"] for r in rows]
    style = dict(color=color, marker=marker, linewidth=2, markersize=9, markeredgecolor="white",
                 label=name)
    axes[0].plot(depth, [r["iops"] / 1000 for r in rows], **style)
    axes[1].plot(depth, [r["p99_us"] for r in rows], **style)
axes[0].set_title("Rate: thousands of requests per second")
axes[1].set_title("p99 latency, µs (log scale)")
axes[1].set_yscale("log")
axes[0].set_ylim(bottom=0)
for ax in axes:
    ax.set_xscale("log", base=2)
    ax.set_xticks([1, 4, 16, 32, 128], ["1", "4", "16", "32", "128"])
    ax.set_xlabel("Queue depth of fio")
    ax.axvline(32, color=charts.MUTED, linewidth=1, linestyle="--")
axes[0].text(34, 2, "device\nqueue: 32", fontsize=13, color=charts.MUTED)
handles, labels = axes[0].get_legend_handles_labels()
fig.legend(handles, labels, loc="outside lower center", ncols=4)
fig.get_layout_engine().set(wspace=0.08)
charts.save(fig, __file__)
