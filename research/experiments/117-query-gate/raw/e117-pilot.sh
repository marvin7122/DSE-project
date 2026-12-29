#!/usr/bin/env bash
# Runs on the server: the A/A pilot, packed6 against three copies of itself.
set -euo pipefail
cd ~/autoresearch/duckdb/e117
{ echo "threads,query,rounds,executions,measure"
  for n in $(seq 1 22); do echo "1,tpch$n,24,2,time"; echo "16,tpch$n,60,10,time"; done
} > plan-pilot.csv
./run_gate.sh plan-pilot.csv tpch.tsv pilot layouts ../bin/packed6 bin/e117-aa1 bin/e117-aa2 bin/e117-aa3
touch DONE_pilot
