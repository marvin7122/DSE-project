#!/usr/bin/env bash
# Runs on the server: what E117_SPINS does to each query, to choose a slowdown of the probe of about 5 %.
set -euo pipefail
cd ~/autoresearch/duckdb/e117
{ echo "threads,query,rounds,executions,measure"
  for n in $(seq 1 22); do echo "1,tpch$n,2,2,time"; echo "16,tpch$n,4,10,time"; done
} > plan-calibrate.csv
for spins in 0 4 16; do
  E117_SPINS=$spins ./run_gate.sh plan-calibrate.csv tpch.tsv calibrate-$spins each ../bin/packed6 bin/e117-slow
done
touch DONE_calibrate
