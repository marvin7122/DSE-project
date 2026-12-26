#!/usr/bin/env bash
# E091, diagnosis after the decision: hardware counters and CPU time per function, one thread, 4 runs of one shape per process.
cd ~/autoresearch/duckdb; r=results/e091/profile; mkdir -p $r
ten=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
source <(sed -n "/^declare -A/,/^)/p" run_shapes.sh)
for name in sparse_text sparse_duplicates dense_orders_three_columns; do
  { printf "ATTACH '$ten' AS tpch (READ_ONLY);\n"; printf 'SET threads=1;\nSET unchained_join=true;\n.output /dev/null\n'; for _ in 1 2 3 4; do echo "${q[$name]};"; done; } > prof091.sql
  for binary in sink text; do
    echo "== $name $binary"
    perf stat -x, -e task-clock,instructions,cycles,branch-misses,page-faults -o $r/$name-$binary.stat bin/$binary -readonly db/shapes.duckdb < prof091.sql > /dev/null 2>&1; grep -v '^#' $r/$name-$binary.stat | cut -d, -f1,3
    perf record -q -F 999 -o prof091.data bin/$binary -readonly db/shapes.duckdb < prof091.sql > /dev/null 2>&1
    perf report -i prof091.data --no-children --stdio -F overhead,symbol 2>/dev/null | grep -E "^ +[0-9]" | sed 's/duckdb:://g' | cut -c1-170 | head -14 | tee $r/$name-$binary.txt
  done
done; rm -f prof091.sql prof091.data
