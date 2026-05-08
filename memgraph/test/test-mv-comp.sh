#!/usr/bin/env bash
set -euo pipefail

SRC_DIR="results"
DST_DIR="_temp/results"

# Ensure destination exists
mkdir -p "$DST_DIR"

# Check source exists
if [[ ! -d "$SRC_DIR" ]]; then
  exit 1
fi

shopt -s nullglob
csv_files=("$SRC_DIR"/*.csv)
shopt -u nullglob

if [[ ${#csv_files[@]} -eq 0 ]]; then
  exit 0
fi

mv "${csv_files[@]}" "$DST_DIR/"
