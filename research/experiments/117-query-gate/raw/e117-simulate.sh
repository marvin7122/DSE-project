#!/usr/bin/env bash
# Runs on the server: rebuild the tool, plan from the pilot with at least 20 rounds, pool the A/A rounds of the pilot
# and of the proof run, and draw 1000 whole gate runs from them, rounds added as the rule says.
set -euo pipefail
cd ~/autoresearch/duckdb/e117
(
  flock 9
  g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Weffc++ -Werror -I. query_gate.cpp -o query_gate
) 9>> $HOME/autoresearch/dse-build/build.lock
./query_gate plan pilot/times.csv pilot/cycles.csv packed6 e117-aa1 100 300 > plan-gate.csv 2> plan-gate.needs
for kind in times cycles; do
  awk -F, -v OFS=, 'FNR == 1 { if (NR == 1) print; next } $4 == "e117-slow" { next } FILENAME ~ /^proof/ { $3 += 1000 } $4 ~ /^e117-aa/ { $4 = "e117-aa1" } { print }' pilot/$kind.csv proof/$kind.csv > pool-$kind.csv
done
./query_gate prove pool-times.csv pool-cycles.csv plan-gate.csv 1000 100 400 packed6 e117-aa1 > prove-pool.txt
awk '$5 > 0 || $6 > 0 || /anywhere/' prove-pool.txt
awk -F, 'NR > 1 { r[$1] += $3 } END { for (t in r) print "threads", t, "planned rounds", r[t] }' plan-gate.csv
touch DONE_simulate
