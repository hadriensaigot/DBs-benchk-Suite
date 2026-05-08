#!/usr/bin/env bash
set -euo pipefail

FILE="$1"

if [[ ! -f "$FILE" ]]; then
  echo "Usage: $0 <input.txt>"
  exit 1
fi

# total number of lines
TOTAL=$(wc -l < "$FILE")

# compute sizes (integer division)
P1=$(( TOTAL / 3 ))
P2=$(( TOTAL / 6 ))
P3=$(( TOTAL / 12 ))
P4=$(( TOTAL / 24 ))

echo "Total lines: $TOTAL"
echo "Partitions:"
echo "  part1: $P1"
echo "  part2: $P2"
echo "  part3: $P3"
echo "  part4: remainder"

# line ranges
L1_END=$P1
L2_END=$(( P1 + P2 ))
L3_END=$(( P1 + P2 + P3 ))

# extract partitions
sed -n "1,${L1_END}p" "$FILE" > part1.txt
sed -n "$((L1_END+1)),$((L2_END))p" "$FILE" > part2.txt
sed -n "$((L2_END+1)),$((L3_END))p" "$FILE" > part3.txt
sed -n "$((L3_END+1)),\$p" "$FILE" > part4.txt

echo "Done:"
wc -l part1.txt part2.txt part3.txt part4.txt
