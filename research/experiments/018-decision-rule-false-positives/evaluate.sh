#!/bin/sh
# Split the 200 runs of one binary into 20 A/A comparisons of 5 + 5 alternating runs and apply the decision rule.
# Arguments: the path of `ab_compare` and the CSV file with the runs (8 lines per run). Output: one CSV row per verdict.
set -eu
compare=$1 runs=$2 directory=$(mktemp -d)
trap 'rm -rf "$directory"' EXIT
awk -v d="$directory" '{ run = int((NR - 1) / 8); c = int(run / 10)
  print > (d "/" (run % 2 ? "b" : "a") c) }' "$runs"
echo "comparison,metric,median_a,median_b,change_percent,runs_a,runs_b,verdict"
for c in $(seq 0 19); do "$compare" "$directory/a$c" "$directory/b$c" | sed "1d; s/^/$c,/"; done
