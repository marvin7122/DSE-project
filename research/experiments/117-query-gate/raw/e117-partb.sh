#!/usr/bin/env bash
# Runs on the server: part B of E117. The shapes, then TPC-H with the gate of part A. Candidates are the three layouts
# of the source f6dace4 that E115 built.
set -euo pipefail
cd ~/autoresearch/duckdb/e117
(
  flock 9
  g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Weffc++ -Werror -I. query_gate.cpp -o query_gate
) 9>> $HOME/autoresearch/dse-build/build.lock
./query_gate plan pilot/times.csv pilot/cycles.csv packed6 e117-aa1 100 300 2>/dev/null | cmp - plan-gate.csv
new="../bin/e115-final ../bin/e115-new2 ../bin/e115-new3"
{ date --iso-8601=seconds; uname -r; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
  (cd ../bin && sha256sum packed6 e115-old2 e115-old3 e115-final e115-new2 e115-new3); } > environment.txt
./run_gate.sh plan-shapes.csv shapes.tsv shapes each ../bin/packed6 ../bin/e115-old2 ../bin/e115-old3 $new
QUERY_GATE=$PWD/query_gate ./run_gate.sh plan-gate.csv tpch.tsv tpch layouts ../bin/packed6 $new
touch DONE_partb
