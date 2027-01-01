#!/usr/bin/env bash
# E127: short bound of queries 21, 18 and 13 with 1 thread: packed10, bin/e127-s1 and the byte-identical copy of packed10
# side by side in 7 rounds (research/run_gate.sh, mode each, 3 counted executions per start).
set -euo pipefail
source ~/autoresearch/duckdb/e127/functions.sh
exec 9>&-
trap 'touch $e/DONE_bound' EXIT
cd $e
{ echo "threads,query,rounds,executions,measure"; for q in tpch21 tpch18 tpch13; do echo "1,$q,7,3,time-only"; done; } > plan-bound.csv
$d/e126/v-a/research/run_gate.sh plan-bound.csv $d/e124/queries.tsv bound each $d/bin/packed10 $d/bin/e127-s1 $d/bin/packed10-control
python3 -I $e/ratios.py bound/times.csv packed10 e127-s1 packed10-control | tee bound/result.txt
