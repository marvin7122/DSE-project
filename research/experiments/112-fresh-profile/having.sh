#!/usr/bin/env bash
# E112: query 18 with the dense aggregation emitting only the groups that pass its HAVING (throwaway).
cd ~/autoresearch/duckdb; trap "touch ~/autoresearch/duckdb/e112/DONE3" EXIT
while [ ! -e e112/DONE2 ]; do sleep 30; done
e112/build.sh e112/v-having e112-having 1 || exit 1; sleep 5
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
query=$(bin/packed6 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = 18")
for v in packed6 e112-having; do bin/$v -readonly $tpch -csv -c "SET unchained_join=true" -c "SET unchained_aggregate=true" -c "${query%;}" > e112/q18-$v.txt; done
cmp e112/q18-packed6.txt e112/q18-e112-having.txt && echo "results equal, $(wc -l < e112/q18-packed6.txt) lines"
e110/measure.sh e112/having 4 "1 16" "tpch18" packed6 packed6-control e112-having
