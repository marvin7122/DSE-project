#!/usr/bin/env bash
# E120 pilot: the baseline against a byte-identical copy of itself (bin/e119-control of e116-f1), 20 rounds of all 88
# queries; then the plan of stage 1. No candidate is timed. Needs e120/query_gate, built from bench/query_gate.cpp.
set -euo pipefail
cd ~/autoresearch/duckdb
cmp bin/e116-f1 bin/e119-control
./e120/queries.sh
python3 -I e120/plan.py results/e119/times.csv e117/plan-shapes.csv e117/plan-gate.csv e120
./e117/run_gate.sh e120/plan-pilot.csv e120/queries.tsv e120/pilot layouts bin/e116-f1 bin/e119-control
e120/query_gate plan e120/pilot/times.csv e120/pilot/cycles.csv e116-f1 e119-control 100 1000 e120/limits.csv \
  > e120/plan-stage1.csv 2> e120/plan-stage1.needs
grep -c "BEYOND" e120/plan-stage1.needs || true
echo "pilot done"
