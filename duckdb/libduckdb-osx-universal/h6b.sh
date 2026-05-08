#!/bin/bash
set -e  # stop on first error

# Compile
gcc -O2 -Wall -Wextra duckdbe.c -o h5

# Ensure executable
chmod +x h5

# Indices
j=8
k=9
l=10

./duckdbe dataset/DB02.csv dataset/DB02.csv dataset/DB0${j}.csv

./duckdbe dataset/DB0${j}.csv dataset/DB0${j}.csv dataset/DB0${k}.csv

./duckdbe dataset/DB0${k}.csv dataset/DB0${k}.csv dataset/DB0${l}.csv
echo "..."  