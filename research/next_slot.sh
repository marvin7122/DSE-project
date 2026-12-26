#!/usr/bin/env bash
# Run the prepared experiments of the next server slot, one after the other, without the laptop.
# Start it on the server, in a reserved slot only: setsid nohup ./next_slot.sh > next_slot.log 2>&1 < /dev/null &
# Expects in ~/autoresearch/duckdb: the sources of E079 in project-e079/, the binary bin/right (E078) and the scripts of E078.
# Results: results/budget-right, results/faults-right, results/e079. The file DONE_NEXT_SLOT appears at the end.
set -uo pipefail
cd ~/autoresearch/duckdb || exit 1
rm -f DONE_NEXT_SLOT; trap 'touch ~/autoresearch/duckdb/DONE_NEXT_SLOT' EXIT
load=$(cut -d ' ' -f 1 /proc/loadavg)
awk -v current_load="$load" 'BEGIN { exit !(current_load < 2) }' || { echo "The server is busy (load $load); nothing started."; exit 1; }
ten=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
step() { echo "== $1, $(date --iso-8601=seconds)"; }

step "profile and page faults of the 22 TPC-H queries (E078)"
mkdir -p results/budget-right results/faults-right
for number in $(seq 1 22); do
  query=$(bin/right -readonly -noheader -list "$ten" -c "SELECT query FROM tpch_queries() WHERE query_nr = $number")
  { printf 'SET threads = 16;\nSET unchained_join = true;\n.output /dev/null\n'; for _ in 1 2 3 4 5 6 7 8; do echo "${query%;};"; done; } > slot.sql
  perf record -q -F 499 -o slot.data bin/right -readonly "$ten" < slot.sql > /dev/null 2>&1
  perf report -i slot.data --no-children --stdio -F period,symbol 2> /dev/null | grep -E "^ +[0-9]" > "results/budget-right/tpch$number.txt"
  # The function that touches a page first causes the page fault.
  perf record -q -e page-faults -c 16 -o slot.data bin/right -readonly "$ten" < slot.sql > /dev/null 2>&1
  perf report -i slot.data --no-children --stdio -F period,symbol 2> /dev/null | grep -E "^ +[0-9]" > "results/faults-right/tpch$number.txt"
done
rm -f slot.sql slot.data

step "TPC-H with one thread (E078)"
mkdir -p results/e078-1thread
REPETITIONS=3 QUERIES="$(printf 'tpch%s ' $(seq 1 22))" ./run_queries.sh bin/right "$ten" 1 results/e078-1thread/sf10-1thread-right-round1.csv

step "build and tests of E079"
rsync -a project-e079/ project-e061/
./build67.sh simd > build67.log 2>&1; cut -c 1-300 build67.log
grep -q '^0 failures' build67.log && grep -q '^100% tests passed' build67.log || { echo "E079 fails its tests; no measurement."; exit 1; }

step "E079: join shapes with 16 threads and one thread, then single joins and TPC-H"
./shapes.sh e079 5 16 right simd
./shapes.sh e079 2 1 right simd
./measure.sh e079 right simd
step "finished"
