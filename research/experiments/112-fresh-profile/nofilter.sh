#!/usr/bin/env bash
# E112: TPC-H without the bitmap and Bloom filters of the unchained join (throwaway; bound of choosing per join).
cd ~/autoresearch/duckdb; trap "touch ~/autoresearch/duckdb/e112/DONE4" EXIT
while [ ! -e e112/DONE3 ]; do sleep 30; done
e112/build.sh e112/v-nofilter e112-nofilter 1 || exit 1; sleep 5
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
for n in $(seq 22); do
  query=$(bin/packed6 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $n")
  for v in packed6 e112-nofilter; do bin/$v -readonly $tpch -csv -c "SET unchained_join=true" -c "SET unchained_aggregate=true" -c "${query%;}" > e112/result-$v.txt; done
  cmp -s e112/result-packed6.txt e112/result-e112-nofilter.txt || echo "results differ: q$n"
done
echo "results compared"
names=$(printf 'tpch%s ' $(seq 22))
e110/measure.sh e112/nofilter 3 "1 16" "$names" packed6 packed6-control e112-nofilter
