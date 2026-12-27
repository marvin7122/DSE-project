#!/usr/bin/env bash
# E101: for every shape and TPC-H query, which table is built and what the bucket table did.
set -u; cd ~/autoresearch/duckdb; tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb; o=e101/count.txt; : > $o
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
for threads in 1 16; do
  for name in "${names[@]}"; do echo "@ $name threads=$threads" >> $o
    bin/e101-count -readonly db/shapes.duckdb -c "ATTACH '$tpch' AS tpch (READ_ONLY)" -c "SET threads=$threads; SET unchained_join=true" -c ".output /dev/null" -c "${q[$name]}" 2>&1 | grep -E "^E101|rror" >> $o
  done
  for n in $(seq 1 22); do echo "@ tpch$n threads=$threads" >> $o
    query=$(bin/e101-count -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $n")
    bin/e101-count -readonly $tpch -c "SET threads=$threads; SET unchained_join=true; SET unchained_aggregate=true" -c ".output /dev/null" -c "${query%;}" 2>&1 | grep -E "^E101|rror" >> $o
  done
done
echo done
