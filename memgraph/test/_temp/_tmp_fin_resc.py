#!/usr/bin/env python3
import argparse
import re
from pathlib import Path

import pandas as pd
import matplotlib.pyplot as plt


def size_mb_from_dataset_dir(dataset_dir: str):
    """
    Extract numeric size in MB from strings like:
      datasets/10mb
      datasets/20mb
      /abs/path/datasets/80mb
    Supports kb/mb/gb.
    """
    s = str(dataset_dir).lower()
    m = re.search(r"/(\d+(?:\.\d+)?)(kb|mb|gb)(?:/|$)", s)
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--results_dir", required=True, help="Directory containing _temp_res*c*.csv files")
    ap.add_argument("--out", default="neo4j_latencies.png", help="Output plot filename (PNG)")
    args = ap.parse_args()

    results_dir = Path(args.results_dir).resolve()
    out_path = Path(args.out).resolve()

    # Adjust this glob if your filenames differ (e.g. _temp_res1c.csv)
    paths = sorted(results_dir.glob("*_temp_res*c*.csv"))
    if not paths:
        raise SystemExit(f"No Neo4j latency CSVs found in {results_dir} matching '*_temp_res*c*.csv'")

    frames = []
    for p in paths:
        df = pd.read_csv(p)

        # Required columns
        required = {"dataset_dir", "latency_sec"}
        missing = required - set(df.columns)
        if missing:
            raise SystemExit(f"{p.name} missing columns: {sorted(missing)}")

        df["source_file"] = p.name
        df["size_mb"] = df["dataset_dir"].apply(size_mb_from_dataset_dir)
        df["latency_sec"] = pd.to_numeric(df["latency_sec"], errors="coerce")
        frames.append(df)

    all_df = pd.concat(frames, ignore_index=True)

    # Keep only valid points
    plot_df = all_df[pd.notna(all_df["size_mb"]) & pd.notna(all_df["latency_sec"])].copy()
    if plot_df.empty:
        raise SystemExit("No valid datapoints after parsing (check dataset_dir format and latency_sec values).")

    plot_df = plot_df.sort_values(["size_mb", "latency_sec"])

    # --- Plot: all datapoints orange ---
    plt.figure()
    plt.scatter(plot_df["size_mb"], plot_df["latency_sec"], color="orange", alpha=0.9)

    plt.title("Neo4j LOAD CSV relationship latencies (all datapoints)")
    plt.xlabel("Dataset size (MB)")
    plt.ylabel("Latency (seconds)")
    plt.tight_layout()
    plt.savefig(out_path, dpi=200)
    plt.close()

    print(f"Saved plot: {out_path}")
    print(f"Datapoints plotted: {len(plot_df)}")
    print("Files used:")
    for p in paths:
        print(" -", p.name)


if __name__ == "__main__":
    main()
