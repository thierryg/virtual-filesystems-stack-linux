# SPDX-License-Identifier: GPL-2.0-only
"""D15-2: latency percentiles of a synchronous reader during a background writer."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/10-io-bench"))
import charts  # noqa: E402
from charts import plt  # noqa: E402

PARTS = {"reader-direct-writer": "Writer: direct, 64 requests in flight",
         "reader-buffered-writer": "Writer: page cache writeback, default wbt"}
tables = {part: charts.table(part) for part in PARTS}
if None in tables.values():
    charts.pending(__file__, "Reader latency percentiles by scheduler", list(PARTS))

fig, axes = plt.subplots(1, 2, sharex=True, sharey=True, layout="constrained")
order = list(charts.SCHEDULERS)
for ax, (part, title) in zip(axes, PARTS.items()):
    for row in tables[part]:
        if row["job"] != "reader":
            continue
        y = order.index(row["scheduler"])
        xs = [row[k] / 1000 for k in ("p50_us", "p95_us", "p99_us", "p999_us")]
        ax.plot([xs[0], xs[-1]], [y, y], color=charts.GRID, linewidth=6, zorder=1,
                solid_capstyle="round")
        for x, (name, color), marker in zip(xs, charts.PERCENTILES.items(), "osD^"):
            ax.scatter(x, y, s=110, color=color, marker=marker, edgecolor="white", zorder=3,
                       label=name if y == 0 else None)
        ax.annotate(f"{xs[2]:.3g} ms", (xs[2], y), (0, 13), textcoords="offset points",
                    ha="center", fontsize=14)
    ax.set_title(title)
    ax.set_xscale("log")
    ax.set_xlabel("4 KiB read latency, ms (log scale)")
    ax.grid(axis="y", visible=False)
    ax.set_yticks(range(len(order)), order)
    ax.set_ylim(len(order) - 0.5, -0.6)
handles, labels = axes[0].get_legend_handles_labels()
fig.legend(handles, labels, loc="outside lower center", ncols=4,
           title="Percentile (the printed value is p99)", title_fontsize=14)
fig.get_layout_engine().set(wspace=0.08)
charts.save(fig, __file__)
