#!/usr/bin/env bash
# E129: the count. Every TPC-DS and TPC-H query and shape once with the counting shell: EXPLAIN ANALYZE as JSON
# (operators above each join) and one line per join on stderr.
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e129; r=$e/count; mkdir -p $r
trap 'touch $e/DONE_count' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
cat $d/e128/queries.tsv $d/e117/tpch.tsv $d/e117/shapes.tsv > $e/all.tsv
while IFS=$'\t' read -r name database sql setup; do
  timeout -k 10 900 $e/count-shell -readonly "$database" -noheader -list ${setup:+-c "$setup"} -c "SET threads = 16" \
    -c "SET unchained_join = true" -c "SET unchained_aggregate = true" -c "EXPLAIN (ANALYZE, FORMAT json) ${sql%;}" \
    > $r/$name.json 2> $r/$name.log 9>&- || echo "FAILED $name"
done < $e/all.tsv
echo "count done"
