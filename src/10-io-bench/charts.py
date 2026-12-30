# SPDX-License-Identifier: GPL-2.0-only
"""charts.py - shared style of the benchmark charts in diagrams/charts/.

A chart reads the medians that report.py wrote to results/vm/PART.csv. When a table is
missing, pending() draws an empty chart that says so: a figure never shows invented data.
"""
import csv
import sys
from pathlib import Path

import matplotlib

matplotlib.use("svg")
import matplotlib.pyplot as plt  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
INK, MUTED, GRID = "#1d2433", "#5b6475", "#dfe5ee"
# One fixed colour and one fixed marker per scheduler, in every chart.
SCHEDULERS = {"none": ("#257de0", "o"), "mq-deadline": ("#f47230", "s"),
              "kyber": ("#00b894", "^"), "bfq": ("#f2a600", "D")}
# Low to high percentile: one hue, light to dark.
PERCENTILES = {"p50": "#9cc3f2", "p95": "#5a9ae6", "p99": "#1f64bd", "p99.9": "#0b2f61"}
matplotlib.rcParams.update({
    "font.family": "DejaVu Sans", "font.size": 15, "svg.fonttype": "none",
    "svg.hashsalt": "vfs-course", "text.color": INK, "axes.labelcolor": INK,
    "axes.edgecolor": MUTED, "xtick.color": MUTED, "ytick.color": INK, "axes.grid": True,
    "grid.color": GRID, "axes.axisbelow": True, "axes.spines.top": False,
    "axes.spines.right": False, "axes.titlesize": 16, "axes.titlelocation": "left",
    "legend.frameon": False, "figure.figsize": (12, 5)})


def table(part: str) -> list[dict] | None:
    """Rows of one part, or None while the campaign has not run."""
    path = ROOT / "results" / "vm" / f"{part}.csv"
    if not path.exists():
        return None
    with path.open(newline="") as lines:
        return [{k: _number(v) for k, v in row.items()} for row in csv.DictReader(lines)]


def _number(text: str):
    try:
        return float(text)
    except ValueError:
        return text


def save(fig, script: str) -> None:
    out = ROOT / "diagrams" / "svg" / (Path(script).stem + ".svg")
    fig.savefig(out, metadata={"Date": None})
    print(f"wrote {out.relative_to(ROOT)}")


def pending(script: str, what: str, parts: list[str]) -> None:
    fig, ax = plt.subplots()
    ax.set_axis_off()
    ax.text(0.5, 0.62, "Results pending", ha="center", fontsize=30)
    ax.text(0.5, 0.46, what, ha="center", fontsize=17)
    ax.text(0.5, 0.32, "src/10-io-bench/campaign.sh " + " ".join(parts), ha="center",
            fontsize=15, color=MUTED, family="DejaVu Sans Mono")
    save(fig, script)
    sys.exit()
