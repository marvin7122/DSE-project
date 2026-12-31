#!/usr/bin/env bash
# E123: the count. Every TPC-H query (SF10) and shape once with the counting shell, then its plan with cardinalities.
set -euo pipefail
cd ~/autoresearch/duckdb
source e108/common.sh
out=e123/count; mkdir -p $out
shell=bin/e123-count
settings=(-c "SET threads = 16" -c "SET unchained_join = true" -c "SET unchained_aggregate = true")
one() { # <name> <database> <setup> <sql>
  local setup=()
  [ -z "$3" ] || setup=(-c "$3")
  $shell -readonly "$2" "${settings[@]}" "${setup[@]}" -c ".output /dev/null" -c "${4%;}" 2> $out/$1.log
  $shell -readonly "$2" "${settings[@]}" "${setup[@]}" -c "EXPLAIN ANALYZE ${4%;}" > $out/$1.plan 2> /dev/null
}
(
  flock 9
  for q in $(seq 1 22); do
    sql=$(bin/packed9 -readonly -noheader -list $tpch -c "SELECT query FROM tpch_queries() WHERE query_nr = $q")
    one $(printf 'q%02d' $q) $tpch "" "$sql"
  done
  while IFS=$'\t' read -r name database sql setup; do one $name $database "$setup" "$sql"; done < e117/shapes.tsv
) 9>> "$HOME/autoresearch/dse-build/build.lock"
grep -H "E123" $out/*.log
