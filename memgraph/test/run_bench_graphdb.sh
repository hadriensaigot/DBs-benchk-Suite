#!/usr/bin/env bash
set -euo pipefail

RESULTS_DIR="_temp/results"
NEO4J_URL="http://localhost:7474"
WAIT_SECS=180

make -s all
mkdir -p "$RESULTS_DIR"

gcc -O2 -Wno-everything test-flowneo4j.c -o test-flowneo4j $(curl-config --cflags --libs)

chmod +x test-params-graph.sh
./test-params-graph.sh

# Prefer brew services on macOS Homebrew installs
if command -v brew >/dev/null && brew services list | grep -q neo4j; then
  brew services restart neo4j
elif command -v neo4j >/dev/null; then
  neo4j restart
else
  exit 1
fi

start_ts=$(date +%s)
while true; do
  # Neo4j returns 200 on / for browser UI when up; any HTTP response means it's listening.
  if curl -sS -o /dev/null --max-time 2 "$NEO4J_URL"; then
    echo "Neo4j is reachable."
    break
  fi

  now_ts=$(date +%s)
  if (( now_ts - start_ts > WAIT_SECS )); then
    echo "ERROR: Neo4j not reachable at $NEO4J_URL after ${WAIT_SECS}s" >&2
    echo "Diagnostics:" >&2
    if command -v brew >/dev/null; then
      brew services list | grep -i neo4j || true
    fi
    if command -v lsof >/dev/null; then
      lsof -nP -iTCP:7474 -sTCP:LISTEN || true
    fi
    exit 1
  fi

  sleep 1
done

./test-flowneo4j --dataset-dir datasets/10mb --neo4j-pass newpassword
./test-flowneo4j --dataset-dir datasets/20mb --neo4j-pass newpassword
./test-flowneo4j --dataset-dir datasets/40mb --neo4j-pass newpassword
./test-flowneo4j --dataset-dir datasets/80mb --neo4j-pass newpassword

chmod +x test-mv-comp.sh
./test-mv-comp.sh

./R2_benchmark datasets/10mb/part1.txt  "$RESULTS_DIR/_tmp_res1.csv"
./R4_benchmark datasets/10mb/part1.txt  "$RESULTS_DIR/_tmp_res1b.csv"

./R2_benchmark datasets/20mb/part2.txt  "$RESULTS_DIR/_tmp_res2.csv"
./R4_benchmark datasets/20mb/part2.txt  "$RESULTS_DIR/_tmp_res2b.csv"

./R2_benchmark datasets/40mb/part3.txt "$RESULTS_DIR/_tmp_res3.csv"
./R4_benchmark datasets/40mb/part3.txt "$RESULTS_DIR/_tmp_res3b.csv"

./R2_benchmark datasets/80mb/part4.txt "$RESULTS_DIR/_tmp_res4.csv"
./R4_benchmark datasets/80mb/part4.txt "$RESULTS_DIR/_tmp_res4b.csv"

