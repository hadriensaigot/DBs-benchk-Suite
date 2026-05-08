#!/usr/bin/env python3
"""
Parse multiple JS files like _tmp/indb01.js, _tmp/indb02.js, ... each containing 4 triplets:
  rows:<int>, total_us:<int>, avg_us:<float>
in the fixed order:
  1) SELECT (Gauss)
  2) SELECTION
  3) PROJECTION
  4) AGGREGATION

For each file:
  - writes plots/<stem>_metrics.png (bar charts for total_us, avg_us_per_op, slowdown, ops)

If >=2 files:
  - writes plots/combined_metrics_indb01_to_indbNN.png (line overlays by file)

Usage:
  python plot_from_js_multi.py --indir _tmp --outdir plots
  python plot_from_js_multi.py --files _tmp/indb01.js _tmp/indb02.js
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

import pandas as pd
import matplotlib.pyplot as plt


WORKLOADS = ["SELECT (Gauss)", "SELECTION", "PROJECTION", "AGGREGATION"]
METRICS = ["total_us", "avg_us_per_op", "slowdown", "ops"]


def sanitize_filename(s: str) -> str:
    s = s.strip().lower()
    s = re.sub(r"[^a-z0-9._-]+", "_", s)
    return s.strip("_") or "plot"


def parse_js_triplets(text: str) -> list[dict]:
    pat = re.compile(
        r"rows\s*:\s*([0-9]+)\s*,\s*"
        r"total_us\s*:\s*([0-9]+)\s*,\s*"
        r"avg_us\s*:\s*([0-9]+(?:\.[0-9]+)?)",
        re.IGNORECASE | re.MULTILINE,
    )
    out = []
    for m in pat.finditer(text):
        out.append(
            {"rows": int(m.group(1)), "total_us": int(m.group(2)), "avg_us": float(m.group(3))}
        )
    return out


def build_df_from_js(path: Path) -> pd.DataFrame:
    text = path.read_text(encoding="utf-8", errors="replace")
    triplets = parse_js_triplets(text)
    if len(triplets) < 4:
        raise ValueError(f"{path}: expected 4 triplets, found {len(triplets)}")
    triplets = triplets[:4]

    df = pd.DataFrame(triplets)
    df["workload"] = WORKLOADS

    df["avg_us_per_op"] = df["avg_us"]
    df["ops"] = df["rows"].astype(float)

    min_total = pd.to_numeric(df["total_us"], errors="coerce").min()
    df["slowdown"] = df["total_us"].astype(float) / float(min_total) if min_total else pd.NA

    return df[["workload", "total_us", "avg_us_per_op", "slowdown", "ops"]]


def plot_per_file(df: pd.DataFrame, title: str, outpath: Path) -> None:
    fig, axes = plt.subplots(nrows=2, ncols=2, figsize=(14, 8), constrained_layout=True)
    axes = axes.ravel()

    x = df["workload"]
    for ax, metric in zip(axes, METRICS):
        y = pd.to_numeric(df[metric], errors="coerce")
        ax.bar(x, y)
        ax.set_title(metric)
        ax.set_xlabel("workload")
        ax.set_ylabel(metric)
        ax.tick_params(axis="x", rotation=35, labelsize=9)

        for i, v in enumerate(y):
            if pd.notna(v):
                ax.text(i, v, f"{v:g}", ha="center", va="bottom", fontsize=8)

    fig.suptitle(title, fontsize=14)
    fig.savefig(outpath, dpi=200)
    plt.close(fig)


def plot_combined(all_dfs: dict[str, pd.DataFrame], outpath: Path) -> None:
    """
    Combined line plots: x=workloads, one line per file stem.
    """
    workloads = WORKLOADS

    fig, axes = plt.subplots(nrows=2, ncols=2, figsize=(14, 8), constrained_layout=True)
    axes = axes.ravel()

    for ax, metric in zip(axes, METRICS):
        for stem, df in all_dfs.items():
            s = df.set_index("workload")[metric].reindex(workloads)
            ax.plot(workloads, s.values, marker="o", label=stem)
        ax.set_title(metric)
        ax.set_xlabel("workload")
        ax.set_ylabel(metric)
        ax.tick_params(axis="x", rotation=35, labelsize=9)
        ax.legend()

    fig.suptitle("Combined metrics across indb*.js", fontsize=14)
    fig.savefig(outpath, dpi=200)
    plt.close(fig)


def discover_files(indir: Path) -> list[Path]:
    # indb01.js, indb02.js, indb03.js, ...
    files = sorted(indir.glob("indb*.js"))
    # sort numerically when possible
    def key(p: Path):
        m = re.search(r"indb(\d+)\.js$", p.name, re.IGNORECASE)
        return (int(m.group(1)) if m else 10**9, p.name.lower())
    return sorted(files, key=key)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument(
        "files",
        nargs="*",
        help="JS files like indb01.js indb02.js (optional, overrides --indir)",
    )
    ap.add_argument(
        "--indir",
        type=str,
        default="_tmp",
        help="Directory containing indb01.js, indb02.js, ...",
    )
    ap.add_argument(
        "--outdir",
        type=str,
        default="plots",
        help="Output directory for plots",
    )
    args = ap.parse_args()

    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)

    if args.files:
        paths = [Path(p) for p in args.files]
    else:
        paths = discover_files(Path(args.indir))

    if not paths:
        print("No JS files found (expected indb01.js, indb02.js, ...)", file=sys.stderr)
        return 2

    all_dfs: dict[str, pd.DataFrame] = {}

    for p in paths:
        if not p.exists():
            print(f"[WARN] Missing file: {p} (skipping)", file=sys.stderr)
            continue
        try:
            df = build_df_from_js(p)
        except Exception as e:
            print(f"[ERROR] Failed parsing {p}: {e}", file=sys.stderr)
            continue

        stem = p.stem  # indb01
        all_dfs[stem] = df

        outpath = outdir / f"{sanitize_filename(stem)}_metrics.png"
        plot_per_file(df, title=f"Metrics for {p.name}", outpath=outpath)
        print(f"[OK] Wrote {outpath}")

    if len(all_dfs) >= 2:
        # Build a nice combined name like indb01_to_indb09 if possible
        stems = sorted(all_dfs.keys())
        combined_name = f"combined_{stems[0]}_to_{stems[-1]}.png"
        combined_path = outdir / combined_name
        plot_combined(all_dfs, combined_path)
        print(f"[OK] Wrote {combined_path}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
