#!/usr/bin/env bash
# E124: throwaway bounds of two ideas. plain-adds: additions of the dense aggregation without lock (1 thread only).
# one-key: one flat key column without NULL is read in one pass.
set -euo pipefail
cd ~/autoresearch/duckdb
trap 'touch ~/autoresearch/duckdb/e124/DONE_bound' EXIT
source e122/functions.sh
e=$PWD/e124
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
for name in plain onekey; do flock 9; build e124-$name $e/v-$name 1; flock -u 9; sleep 5; done
rm -rf $e/build-release $e/project-release
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
flock 9
for spec in "e124-plain 1 18 13" "e124-onekey 16 21 9 5"; do
  read -r binary threads numbers <<< "$spec"
  for n in $numbers; do
    query=$(bin/packed10 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $n")
    for b in packed10 $binary; do
      bin/$b -readonly -csv $tpch -c "SET threads = $threads" -c "SET unchained_join = true" -c \
        "SET unchained_aggregate = true" -c "${query%;}" | sha256sum > $e/result-$b.txt
    done
    cmp -s $e/result-packed10.txt $e/result-$binary.txt && echo "same result: $binary q$n" || echo \
      "DIFFERENT result: $binary q$n"
  done
done
flock -u 9; exec 9>&-
cd e124
pick() { echo "threads,query,rounds,executions,measure"; for s in "$@"; do grep "^$s," plan.csv; done; }
pick 1,tpch18 1,tpch13 > plan-plain.csv
pick 1,tpch21 1,tpch9 1,tpch5 16,tpch21 16,tpch9 16,tpch5 > plan-onekey.csv
for name in plain onekey; do
  v/research/run_gate.sh plan-$name.csv queries.tsv bound-$name each ~/autoresearch/duckdb/bin/packed10 \
    ~/autoresearch/duckdb/bin/e124-$name ~/autoresearch/duckdb/bin/packed10-control
  for c in e124-$name packed10-control; do ./query_gate judge bound-$name/times.csv bound-$name/cycles.csv \
    bound-$name/plan.csv packed10 $c > judge-bound-$c-$name.txt || true; done
done
echo "bounds done"
