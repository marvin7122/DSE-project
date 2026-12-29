#!/usr/bin/env bash
# Runs on the server: rebuild the judging tool under the build lock and write the ten shapes and their plan.
set -euo pipefail
cd ~/autoresearch/duckdb/e117
(
  flock 9
  g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Weffc++ -Werror -I. query_gate.cpp -o query_gate
) 9>> $HOME/autoresearch/dse-build/build.lock
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
source <(sed -n '/^declare -A q=(/,/^names=/p' ../run_shapes.sh)
: > shapes.tsv
echo "threads,query,rounds,executions,measure" > plan-shapes.csv
for name in "${names[@]}"; do
  printf '%s\t%s\t%s\t%s\n' "$name" "$HOME/autoresearch/duckdb/db/shapes.duckdb" "${q[$name]}" "ATTACH '$tpch' AS tpch (READ_ONLY);" >> shapes.tsv
  printf '1,%s,12,2,time\n16,%s,30,10,time\n' "$name" "$name" >> plan-shapes.csv
done
wc -l shapes.tsv plan-shapes.csv
(cd .. && sha256sum bin/packed6 bin/e115-old2 bin/e115-old3 bin/e115-final bin/e115-new2 bin/e115-new3 | cut -c1-16,65-)
for f in duckdb_extension/src src; do diff -rq ../e115/v-final/$f ../e115/v-base/$f || true; done
(cd ../e115/v-final && find src duckdb_extension -type f | LC_ALL=C sort | xargs sha256sum) > source-v-final.sha
wc -l source-v-final.sha
