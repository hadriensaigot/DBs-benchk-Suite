#!/bin/bash
set -euo pipefail

# -----------------------------
# Prep
# -----------------------------
mkdir -p _tmp

# Setup DuckDB environment
[ -f "./h6b.sh" ] || exit 1
chmod +x ./h6b.sh
./h6b.sh

# -----------------------------
# Build settings
# -----------------------------
COMPILER=gcc
CFLAGS="-O2"
INCLUDES="-I."
LIBS="-L. -lduckdb -lm -Wl,-rpath,@loader_path"

PROGRAMS=(duckdba duckdbb duckdbc duckdbd)

DATASETS=(
  dataset/DB01.csv
  dataset/DB02.csv
  dataset/DB03.csv
  dataset/DB04.csv
  dataset/DB05.csv
  dataset/DB06.csv
  dataset/DB07.csv
  dataset/DB08.csv
  dataset/DB09.csv
)

# -----------------------------
# Sanity checks
# -----------------------------
for d in "${DATASETS[@]}"; do
  [ -f "$d" ] || exit 1
done

# -----------------------------
# Build DuckDB programs
# -----------------------------
for p in "${PROGRAMS[@]}"; do
  [ -f "$p.c" ] || exit 1
  $COMPILER $CFLAGS $INCLUDES "$p.c" -o "$p" $LIBS
  chmod +x "$p"
done

# -----------------------------
# Build aggregator
# -----------------------------
AGG_SRC="../../hiredisben/hiredis/hiredistub.c"
[ -f "$AGG_SRC" ] || exit 1

$COMPILER $CFLAGS "$AGG_SRC" -o hiredistub
chmod +x ./hiredistub

# -----------------------------
# Run datasets
# -----------------------------
for d in "${DATASETS[@]}"; do
  for p in "${PROGRAMS[@]}"; do
    ./"$p" 1 "$d"
  done

  for f in _tmp/in1.js _tmp/in2.js _tmp/in3.js _tmp/in4.js; do
    [ -f "$f" ] || exit 1
  done

  dbnum="$(basename "$d" .csv | sed -E 's/^DB//')"
  out_js="_tmp/indb${dbnum}.js"

  ./hiredistub "$out_js" _tmp/in1.js _tmp/in2.js _tmp/in3.js _tmp/in4.js
  [ -f "$out_js" ] || exit 1
done

# -----------------------------
# Average per DB
# -----------------------------
for i in 01 02 03 04 05 06 07 08 09; do
  IN="_tmp/indb${i}.js"
  OUT="_tmp/avg_indb${i}.js"
  [ -f "$IN" ] || continue

  awk '
    BEGIN {
      sum_rows = sum_total = sum_avg = 0
      cnt_rows = cnt_total = cnt_avg = 0
    }
    { gsub(/[{},;]/, "") }
    {
      for (j = 1; j <= NF; j++) {
        if ($j == "rows:")     { sum_rows += $(j+1);  cnt_rows++ }
        if ($j == "total_us:") { sum_total += $(j+1); cnt_total++ }
        if ($j == "avg_us:")   { sum_avg += $(j+1);   cnt_avg++ }
      }
    }
    END {
      avg_rows  = (cnt_rows  ? sum_rows  / cnt_rows  : 0)
      avg_total = (cnt_total ? sum_total / cnt_total : 0)
      avg_avg   = (cnt_avg   ? sum_avg   / cnt_avg   : 0)

      printf "module.exports = {\n"              > "'"$OUT"'"
      printf "  rows: %d,\n", avg_rows           >> "'"$OUT"'"
      printf "  total_us: %d,\n", avg_total      >> "'"$OUT"'"
      printf "  avg_us: %.6f\n", avg_avg         >> "'"$OUT"'"
      printf "};\n"                               >> "'"$OUT"'"
    }
  ' "$IN"
done

# -----------------------------
# Build CSV summary
# -----------------------------
OUT="_tmp/_JHFVB0.csv"
printf "db,rows,total_us,avg_us\n" > "$OUT"

for i in 01 02 03 04 05 06 07 08 09; do
  IN="_tmp/avg_indb${i}.js"
  [ -f "$IN" ] || continue

  awk -v db="DB${i}" '
    BEGIN { rows=""; total=""; avg="" }
    { gsub(/[{},;]/, "") }
    {
      for (j = 1; j <= NF; j++) {
        if ($j == "rows:")     rows  = $(j+1)
        if ($j == "total_us:") total = $(j+1)
        if ($j == "avg_us:")   avg   = $(j+1)
      }
    }
    END {
      if (rows != "" && total != "" && avg != "")
        printf "%s,%d,%d,%.6f\n", db, rows, total, avg
    }
  ' "$IN" >> "$OUT"
done
