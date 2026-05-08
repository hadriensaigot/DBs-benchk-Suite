#!/usr/bin/env python3
import os
import sys

SIZES = [3_000_000, 1_500_000, 700_000, 350_000]

def make_batch(input_csv: str, nrows: int, out_csv: str) -> None:
    with open(input_csv, "r", encoding="utf-8", errors="replace", newline="") as fin:
        header = fin.readline()
        if not header:
            raise RuntimeError("Input file is empty")

        with open(out_csv, "w", encoding="utf-8", newline="") as fout:
            fout.write(header)
            written = 0
            for line in fin:
                fout.write(line)
                written += 1
                if written >= nrows:
                    break

    print(f"Wrote {out_csv}: header + {written:,} rows")

def main():
    if len(sys.argv) != 2:
        print("Usage: python3 make_people_batches.py people.csv")
        sys.exit(2)

    input_csv = sys.argv[1]
    if not os.path.isfile(input_csv):
        print(f"Not a file: {input_csv}")
        sys.exit(2)

    base_dir = os.path.dirname(os.path.abspath(input_csv))
    for n in SIZES:
        out_csv = os.path.join(base_dir, f"peoplebatch_{n}.csv")
        make_batch(input_csv, n, out_csv)

if __name__ == "__main__":
    main()
