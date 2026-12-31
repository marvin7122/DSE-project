#!/usr/bin/env bash
# E124: the queries without a verdict in main/, afresh with packed10 alone; query_gate adds rounds by the width only.
set -euo pipefail
cd ~/autoresearch/duckdb/e124
trap 'touch ~/autoresearch/duckdb/e124/DONE_more' EXIT
{ head -1 main/plan.csv; for n in 1 4 6 7 11 12 17; do grep "^16,tpch$n," plan.csv; done; } > plan-more.csv
QUERY_GATE=$PWD/query_gate v/research/run_gate.sh plan-more.csv queries.tsv more each $PWD/duckdb \
  $HOME/autoresearch/duckdb/bin/packed10
./query_gate judge more/times.csv more/cycles.csv more/plan.csv duckdb packed10 > judge-more.txt || true
echo "more done"
