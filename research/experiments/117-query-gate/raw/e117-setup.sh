#!/usr/bin/env bash
# Runs on the server. Set up e117/: the judging tool, the queries of TPC-H and copies of packed6 under own names.
set -euo pipefail
cd ~/autoresearch/duckdb/e117
g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Weffc++ -Werror -I. query_gate.cpp -o query_gate
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
: > tpch.tsv
for n in $(seq 1 22); do
  sql=$(../bin/packed6 -readonly -csv -noheader "$tpch" "SELECT replace(replace(replace(query, chr(13), ' '), chr(10), ' '), chr(9), ' ') FROM tpch_queries() WHERE query_nr = $n;" </dev/null)
  sql=${sql#\"}; sql=${sql%\"}; sql=${sql//\"\"/\"}
  ! grep -q -- '--' <<< "$sql" || { echo "comment in query $n" >&2; exit 1; }
  printf 'tpch%s\t%s\t%s\n' "$n" "$tpch" "$sql" >> tpch.tsv
done
mkdir -p bin
for i in 1 2 3; do [ -e bin/e117-aa$i ] || cp ../bin/packed6 bin/e117-aa$i; done
sha256sum ../bin/packed6 bin/e117-aa* | cut -c1-16
wc -l tpch.tsv; head -c 300 tpch.tsv; echo
