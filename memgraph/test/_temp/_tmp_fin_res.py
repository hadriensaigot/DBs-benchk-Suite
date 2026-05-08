#!/usr/bin/env python3
"""
Parse *_tmp_res{1..4}*.csv and *_tmp_res{1..4}b*.csv benchmark outputs, compute time/load metrics,
compute bandwidth, and plot results with overlays (res1..res4 on the same figures).

Also parses Neo4j latency CSVs: *_temp_res{1..4}c*.csv
and plots all latency datapoints (latency_sec) as orange scatter points.

Usage:
  python plot_metrics.py --results_dir ./results --out_dir ./plots --base_dir .

Outputs:
  - plots/merged_metrics.csv
  - plots/<metric>_vs_size.png
  - plots/neo4j_latencies_vs_size.png
"""

from __future__ import annotations

import argparse
import glob
import re
from pathlib import Path
from typing import Optional

import pandas as pd
import matplotlib.pyplot as plt


# -------------------------
# Helpers
# -------------------------
def infer_size_mb_from_path(dataset_path: str) -> Optional[float]:
    """Infer dataset size from path like 'datasets/10mb/part1.txt' -> 10 (MB). Supports kb/mb/gb."""
    m = re.search(r"/(\d+(?:\.\d+)?)(kb|mb|gb)/", dataset_path.lower())
    if not m:
        return None
    val = float(m.group(1))
    unit = m.group(2)
    if unit == "kb":
        return val / 1024.0
    if unit == "mb":
        return val
    if unit == "gb":
        return val * 1024.0
    return None


def get_file_size_bytes_if_exists(dataset_path: str, base_dir: Path) -> Optional[int]:
    """Try to locate dataset file and read true file size in bytes."""
    p = Path(dataset_path)
    if not p.is_absolute():
        p = (base_dir / p).resolve()
    if p.exists() and p.is_file():
        return p.stat().st_size
    return None


def extract_size_key(dataset_path: str) -> str:
    """Return key like '10mb', '1gb' from dataset path, else 'unknown'."""
    m = re.search(r"/(\d+(?:\.\d+)?(?:kb|mb|gb))/", dataset_path.lower())
    return m.group(1) if m else "unknown"


def size_key_to_mb(sk: str) -> Optional[float]:
    """Convert '10mb'/'1gb' to MB float."""
    m = re.fullmatch(r"(\d+(?:\.\d+)?)(kb|mb|gb)", sk)
    if not m:
        return None
    val = float(m.group(1))
    unit = m.group(2)
    if unit == "kb":
        return val / 1024.0
    if unit == "mb":
        return val
    if unit == "gb":
        return val * 1024.0
    return None


def parse_res_tag(filename: str) -> tuple[Optional[int], Optional[str]]:
    """
    Extract (res_num, variant) from file name.
    Examples:
      foo_tmp_res1.csv   -> (1, 'a')
      foo_tmp_res2b.csv  -> (2, 'b')
      foo_tmp_res4b_run3.csv -> (4, 'b')
    """
    m = re.search(r"_tmp_res([1-4])(b)?", filename.lower())
    if not m:
        return None, None
    res_num = int(m.group(1))
    variant = "b" if m.group(2) else "a"
    return res_num, variant


def parse_neo4j_resc_tag(filename: str) -> Optional[int]:
    """
    Extract res number from neo4j files like:
      _temp_res1c.csv, foo_temp_res4c_run2.csv -> 1..4
    """
    m = re.search(r"_temp_res([1-4])c", filename.lower())
    return int(m.group(1)) if m else None


def read_any_csv(path: Path) -> pd.DataFrame:
    return pd.read_csv(path)


def ensure_cols(df: pd.DataFrame, cols: list[str]) -> pd.DataFrame:
    for c in cols:
        if c not in df.columns:
            df[c] = pd.NA
    return df


def compute_bandwidth_columns(df: pd.DataFrame, base_dir: Path, load_time_col: str, edges_col_preferred: str) -> pd.DataFrame:
    """
    Add:
      - edges_per_sec
      - mb_per_sec
    """
    df[load_time_col] = pd.to_numeric(df[load_time_col], errors="coerce")

    if edges_col_preferred in df.columns:
        df[edges_col_preferred] = pd.to_numeric(df[edges_col_preferred], errors="coerce")
    df["edges_total_num"] = pd.to_numeric(df.get("edges_total", pd.NA), errors="coerce")

    edges_for_bw = df.get(edges_col_preferred, pd.Series([pd.NA] * len(df)))
    df["edges_for_bw"] = edges_for_bw.where(pd.notna(edges_for_bw), df["edges_total_num"])
    df["edges_per_sec"] = df["edges_for_bw"] / df[load_time_col]

    file_sizes = []
    inferred_sizes_mb = []
    for ds in df["dataset"].astype(str).tolist():
        file_sizes.append(get_file_size_bytes_if_exists(ds, base_dir))
        inferred_sizes_mb.append(infer_size_mb_from_path(ds))

    df["file_size_bytes"] = file_sizes
    df["inferred_size_mb"] = inferred_sizes_mb

    df["mb_per_sec"] = pd.NA
    has_bytes = pd.notna(df["file_size_bytes"]) & pd.notna(df[load_time_col])
    df.loc[has_bytes, "mb_per_sec"] = (df.loc[has_bytes, "file_size_bytes"].astype(float) / 1e6) / df.loc[has_bytes, load_time_col]

    no_bytes = (~pd.notna(df["file_size_bytes"])) & pd.notna(df["inferred_size_mb"]) & pd.notna(df[load_time_col])
    df.loc[no_bytes, "mb_per_sec"] = df.loc[no_bytes, "inferred_size_mb"].astype(float) / df.loc[no_bytes, load_time_col]

    return df


def plot_overlay_lines(df: pd.DataFrame, x: str, y: str, series_col: str, title: str, out_path: Path) -> None:
    """Plot y vs x with one line per series."""
    df2 = df[pd.notna(df[x])].copy()
    df2 = df2.sort_values([series_col, x])

    plt.figure()
    for s, g in df2.groupby(series_col):
        g = g.sort_values(x)
        plt.plot(g[x], g[y], marker="o", label=str(s))

    plt.title(title)
    plt.xlabel(x)
    plt.ylabel(y)
    plt.xticks(rotation=30, ha="right")
    plt.legend()
    plt.tight_layout()
    plt.savefig(out_path, dpi=200)
    plt.close()


def plot_neo4j_latency_scatter(neo_df: pd.DataFrame, out_path: Path) -> None:
    """
    Scatter plot of all Neo4j latency datapoints (seconds) vs dataset size (MB).
    All points are orange.
    """
    df = neo_df.copy()
    df["size_mb"] = pd.to_numeric(df["size_mb"], errors="coerce")
    df["latency_sec"] = pd.to_numeric(df["latency_sec"], errors="coerce")
    df = df[pd.notna(df["size_mb"]) & pd.notna(df["latency_sec"])]

    plt.figure()
    # User explicitly requested orange datapoints
    plt.scatter(df["size_mb"], df["latency_sec"], color="orange", alpha=0.9)

    plt.title("Neo4j relationship LOAD CSV latencies (all datapoints) vs dataset size")
    plt.xlabel("size_mb")
    plt.ylabel("latency_sec")
    plt.xticks(rotation=30, ha="right")
    plt.tight_layout()
    plt.savefig(out_path, dpi=200)
    plt.close()


# -------------------------
# Main
# -------------------------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--results_dir", type=str, required=True, help="Directory containing benchmark CSV outputs")
    ap.add_argument("--out_dir", type=str, default="./plots", help="Output directory for plots")
    ap.add_argument("--base_dir", type=str, default=".", help="Base directory to resolve relative dataset paths for file size lookup")
    args = ap.parse_args()

    results_dir = Path(args.results_dir).resolve()
    out_dir = Path(args.out_dir).resolve()
    base_dir = Path(args.base_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    # -------------------------
    # Existing: SNAP benchmark CSVs (_tmp_res*.csv, _tmp_res*b*.csv)
    # -------------------------
    paths = []
    for n in range(1, 5):
        paths += [Path(p) for p in glob.glob(str(results_dir / f"*_tmp_res{n}*.csv"))]
        paths += [Path(p) for p in glob.glob(str(results_dir / f"*_tmp_res{n}b*.csv"))]
    paths = sorted(set(paths))

    if not paths:
        raise SystemExit(f"No matching SNAP CSVs found in: {results_dir}")

    frames = []
    for p in paths:
        res_num, variant = parse_res_tag(p.name)
        if res_num is None:
            continue

        df = read_any_csv(p)

        df = ensure_cols(df, ["dataset"])
        df["source_file"] = p.name
        df["res_num"] = res_num
        df["res_variant"] = variant
        df["series"] = df["res_num"].astype(str).radd("res") + df["res_variant"]
        df["size_key"] = df["dataset"].astype(str).apply(extract_size_key)
        df["size_mb"] = df["size_key"].astype(str).apply(lambda s: size_key_to_mb(s) if s != "unknown" else None)

        df = ensure_cols(df, [
            "graph_load_time_sec",
            "lcc_extraction_time_sec",
            "load_time_sec",
            "lwcc_time_sec",
            "bfs_time_sec",
            "edges_loaded",
            "edges_total",
        ])

        has_load_time_sec = df["load_time_sec"].notna().any()
        load_time_col = "load_time_sec" if has_load_time_sec else "graph_load_time_sec"
        edges_col_preferred = "edges_loaded" if df["edges_loaded"].notna().any() else "edges_total"

        df = compute_bandwidth_columns(df, base_dir, load_time_col=load_time_col, edges_col_preferred=edges_col_preferred)

        df["load_time_best"] = pd.to_numeric(df["load_time_sec"], errors="coerce")
        if df["load_time_best"].isna().all():
            df["load_time_best"] = pd.to_numeric(df["graph_load_time_sec"], errors="coerce")

        for c in ["lwcc_time_sec", "lcc_extraction_time_sec", "bfs_time_sec"]:
            df[c] = pd.to_numeric(df[c], errors="coerce")

        frames.append(df)

    all_df = pd.concat(frames, ignore_index=True)

    agg = (
        all_df
        .groupby(["series", "size_key", "size_mb"], dropna=False)
        .agg({
            "load_time_best": "mean",
            "lwcc_time_sec": "mean",
            "lcc_extraction_time_sec": "mean",
            "bfs_time_sec": "mean",
            "edges_per_sec": "mean",
            "mb_per_sec": "mean",
        })
        .reset_index()
    )

    merged_csv = out_dir / "merged_metrics.csv"
    agg.to_csv(merged_csv, index=False)
    print(f"Saved merged metrics: {merged_csv}")

    plot_df = agg[pd.notna(agg["size_mb"])].copy()

    plot_overlay_lines(plot_df, "size_mb", "load_time_best", "series",
                       "Graph load time vs dataset size (res1..res4 overlays)",
                       out_dir / "load_time_vs_size.png")

    plot_overlay_lines(plot_df, "size_mb", "edges_per_sec", "series",
                       "Load bandwidth (edges/sec) vs dataset size (res1..res4 overlays)",
                       out_dir / "edges_per_sec_vs_size.png")

    plot_overlay_lines(plot_df, "size_mb", "mb_per_sec", "series",
                       "Load bandwidth (MB/sec) vs dataset size (res1..res4 overlays)",
                       out_dir / "mb_per_sec_vs_size.png")

    plot_overlay_lines(plot_df, "size_mb", "lwcc_time_sec", "series",
                       "LWCC time vs dataset size (res1..res4 overlays)",
                       out_dir / "lwcc_time_vs_size.png")

    plot_overlay_lines(plot_df, "size_mb", "lcc_extraction_time_sec", "series",
                       "LCC extraction time vs dataset size (res1..res4 overlays)",
                       out_dir / "lcc_time_vs_size.png")

    plot_overlay_lines(plot_df, "size_mb", "bfs_time_sec", "series",
                       "BFS time vs dataset size (res1..res4 overlays)",
                       out_dir / "bfs_time_vs_size.png")

    # -------------------------
    # NEW: Neo4j latency datapoints from *_temp_res{1..4}c*.csv
    # -------------------------
    neo_paths = []
    for n in range(1, 5):
        neo_paths += [Path(p) for p in glob.glob(str(results_dir / f"*_temp_res{n}c*.csv"))]
    neo_paths = sorted(set(neo_paths))

    if neo_paths:
        neo_frames = []
        for p in neo_paths:
            df = read_any_csv(p)
            # Expected columns:
            # dataset_dir, neo4j_url, neo4j_db, neo4j_import_dir, rel_type, latency_ms, latency_sec
            df = ensure_cols(df, ["dataset_dir", "latency_sec"])
            df["source_file"] = p.name
            df["res_num"] = parse_neo4j_resc_tag(p.name)
            df["size_key"] = df["dataset_dir"].astype(str).apply(extract_size_key)
            df["size_mb"] = df["size_key"].astype(str).apply(lambda s: size_key_to_mb(s) if s != "unknown" else None)
            df["latency_sec"] = pd.to_numeric(df["latency_sec"], errors="coerce")
            neo_frames.append(df)

        neo_df = pd.concat(neo_frames, ignore_index=True)

        neo_plot_path = out_dir / "neo4j_latencies_vs_size.png"
        plot_neo4j_latency_scatter(neo_df, neo_plot_path)
        print(f"Saved Neo4j latency scatter: {neo_plot_path}")
    else:
        print("No Neo4j latency CSVs (*_temp_res{1..4}c*.csv) found; skipping Neo4j plot.")

    print(f"Saved plots to: {out_dir}")
    print("Plots created:")
    for p in [
        "load_time_vs_size.png",
        "lwcc_time_vs_size.png",
        "lcc_time_vs_size.png",
        "bfs_time_vs_size.png",
        "edges_per_sec_vs_size.png",
        "mb_per_sec_vs_size.png",
        "neo4j_latencies_vs_size.png",
    ]:
        print(" -", out_dir / p)


if __name__ == "__main__":
    main()
