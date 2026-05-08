#!/usr/bin/env python3
"""
Plot metrics from CSV files named: _tmp_0.csv ... _tmp_3.csv

Expected CSV header:
workload,total_us,avg_us_per_op,slowdown,ops

Example row:
SELECT (Gauss),717,0.835664,1.000000,858
"""

from __future__ import annotations

import os
import re
import sys
from pathlib import Path

import pandas as pd
import matplotlib.pyplot as plt


FILES = [f"_tmp_{j}.csv" for j in range(4)]
METRICS = ["total_us", "avg_us_per_op", "slowdown", "ops"]


def sanitize_filename(s: str) -> str:
    s = s.strip().lower()
    s = re.sub(r"[^a-z0-9._-]+", "_", s)
    return s.strip("_") or "plot"


def read_one_csv(path: Path) -> pd.DataFrame:
    df = pd.read_csv(path)

    required = {"workload", *METRICS}
    missing = required - set(df.columns)
    if missing:
        raise ValueError(f"{path}: missing columns: {sorted(missing)}")

    # Ensure types
    df = df.copy()
    df["workload"] = df["workload"].astype(str)
    for m in METRICS:
        df[m] = pd.to_numeric(df[m], errors="coerce")

    # Drop rows with no workload or all-metric NaN
    df = df.dropna(subset=["workload"])
    if df[METRICS].isna().all(axis=1).any():
        df = df[~df[METRICS].isna().all(axis=1)]

    return df


def plot_per_file(df: pd.DataFrame, title: str, outpath: Path) -> None:
    # One subplot per metric
    fig, axes = plt.subplots(nrows=2, ncols=2, figsize=(14, 8), constrained_layout=True)
    axes = axes.ravel()

    x = df["workload"]

    for ax, metric in zip(axes, METRICS):
        y = df[metric]
        ax.bar(x, y)
        ax.set_title(metric)
        ax.set_xlabel("workload")
        ax.set_ylabel(metric)
        ax.tick_params(axis="x", rotation=35, labelsize=9)

        # Optional: annotate bars
        for i, v in enumerate(y):
            if pd.notna(v):
                ax.text(i, v, f"{v:g}", ha="center", va="bottom", fontsize=8, rotation=0)

    fig.suptitle(title, fontsize=14)
    fig.savefig(outpath, dpi=200)
    plt.close(fig)


def plot_combined(all_dfs: dict[int, pd.DataFrame], outpath: Path) -> None:
    """
    Combined line plots: for each metric, workloads on x, one line per j.
    Assumes workload categories match across files (but handles missing gracefully).
    """
    # Build a union of workloads
    workloads = sorted(set().union(*[set(df["workload"]) for df in all_dfs.values()]))

    fig, axes = plt.subplots(nrows=2, ncols=2, figsize=(14, 8), constrained_layout=True)
    axes = axes.ravel()

    for ax, metric in zip(axes, METRICS):
        for j, df in all_dfs.items():
            s = df.set_index("workload")[metric].reindex(workloads)
            ax.plot(workloads, s.values, marker="o", label=f"j={j}")
        ax.set_title(metric)
        ax.set_xlabel("workload")
        ax.set_ylabel(metric)
        ax.tick_params(axis="x", rotation=35, labelsize=9)
        ax.legend()

    fig.suptitle("Combined metrics across _tmp_j.csv (j=0..3)", fontsize=14)
    fig.savefig(outpath, dpi=200)
    plt.close(fig)


def main() -> int:
    outdir = Path("plots")
    outdir.mkdir(exist_ok=True)

    all_dfs: dict[int, pd.DataFrame] = {}

    for j, fname in enumerate(FILES):
        path = Path(fname)
        if not path.exists():
            print(f"[WARN] Missing file: {path} (skipping)", file=sys.stderr)
            continue

        try:
            df = read_one_csv(path)
        except Exception as e:
            print(f"[ERROR] Failed reading {path}: {e}", file=sys.stderr)
            continue

        all_dfs[j] = df
        outpath = outdir / f"{sanitize_filename(path.stem)}_metrics.png"
        plot_per_file(df, title=f"Metrics for {fname}", outpath=outpath)
        print(f"[OK] Wrote {outpath}")

    if len(all_dfs) >= 2:
        combined_path = outdir / "combined_metrics_j0_to_j3.png"
        plot_combined(all_dfs, combined_path)
        print(f"[OK] Wrote {combined_path}")
    else:
        print("[INFO] Not enough files to make combined plot (need at least 2).")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
