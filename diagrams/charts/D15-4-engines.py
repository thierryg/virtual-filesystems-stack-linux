# SPDX-License-Identifier: GPL-2.0-only
"""D15-4: buffered, direct, and io_uring 4 KiB random reads of one device."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/10-io-bench"))
import charts  # noqa: E402
from charts import plt  # noqa: E402

NAMES = {"buffered-cold": "buffered, cold cache", "buffered-warm": "buffered, warm cache",
         "direct-pread": "direct pread()", "uring-qd1": "io_uring, depth 1",
         "uring-qd32": "io_uring, depth 32", "uring-qd32-fixed": "  + fixed buffers, files",
         "uring-qd32-sqpoll": "  + SQPOLL"}
rows = charts.table("engines")
if rows is None:
    charts.pending(__file__, "Buffered, direct, and io_uring reads", ["engines"])

value = {r["case"].removeprefix("none_"): r for r in rows}
fig, axes = plt.subplots(1, 2, sharey=True, layout="constrained")
ys = range(len(NAMES))
for ax, key, scale, title in ((axes[0], "iops", 1000, "Thousands of reads per second (log scale)"),
                              (axes[1], "p99_us", 1, "p99 latency, µs (log scale)")):
    xs = [value[k][key] / scale for k in NAMES]
    ax.hlines(ys, min(xs) / 2, xs, color=charts.GRID, linewidth=3)
    ax.scatter(xs, ys, s=120, color="#257de0", zorder=3)
    for x, y in zip(xs, ys):
        ax.annotate(f"{x:.0f}" if x >= 100 else f"{x:.3g}", (x, y), (11, -5), textcoords="offset points", fontsize=14)
    ax.set_xscale("log")
    ax.set_xlim(min(xs) / 2, max(xs) * 3)
    ax.set_title(title)
    ax.grid(axis="y", visible=False)
axes[0].set_yticks(ys, NAMES.values())
axes[0].invert_yaxis()
fig.get_layout_engine().set(wspace=0.08)
charts.save(fig, __file__)
