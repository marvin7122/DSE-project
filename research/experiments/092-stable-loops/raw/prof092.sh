#!/usr/bin/env bash
# E092, diagnosis after the decision: dense_orders_three_columns with one thread, 8 queries in one process.
cd ~/autoresearch/duckdb; r=results/e092/profile; mkdir -p $r
ten=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
source <(sed -n "/^declare -A/,/^)/p" run_shapes.sh)
{ printf "ATTACH '$ten' AS tpch (READ_ONLY);\nSET threads=1;\nSET unchained_join=true;\n.output /dev/null\n"; for _ in $(seq 8); do echo "${q[dense_orders_three_columns]};"; done; } > prof092.sql
for binary in stable stable-text; do
  echo "== $binary"
  perf stat -x, -e task-clock,cycles,instructions,cache-misses,L1-dcache-load-misses,dTLB-load-misses -o $r/$binary.stat bin/$binary -readonly db/shapes.duckdb < prof092.sql > /dev/null 2>&1; grep -v '^#' $r/$binary.stat | cut -d, -f1,3
  perf record -q -F 1999 -o prof092.data bin/$binary -readonly db/shapes.duckdb < prof092.sql > /dev/null 2>&1
  perf report -i prof092.data --no-children --stdio -F period,symbol 2>/dev/null | grep -E "^ +[0-9]" | sed 's/duckdb:://g' | cut -c1-200 | head -12 | tee $r/$binary.txt
done; rm -f prof092.sql prof092.data
