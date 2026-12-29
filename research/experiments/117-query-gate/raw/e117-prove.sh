#!/usr/bin/env bash
# Runs on the server: one fresh evaluation with the plan of the pilot. Each round starts packed6, a copy of it (the
# A/A case) and the binary with the slowed probe (8 spins per probe row) next to each other.
set -euo pipefail
cd ~/autoresearch/duckdb/e117
cp plan-100-300.csv plan.csv
E117_SPINS=8 ./run_gate.sh plan.csv tpch.tsv proof each ../bin/packed6 bin/e117-aa2 bin/e117-slow
touch DONE_proof
