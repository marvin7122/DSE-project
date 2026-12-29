#!/usr/bin/env bash
# E115, rule 3: after 16 rounds with 16 threads, tpch4 and tpch6 were over their limit with a control spread above it,
# so as many rounds again are measured, of all queries (rounds 17 to 32). One lock per round.
set -eu; cd ~/autoresearch/duckdb; source e115/functions.sh; r=results/e115
[ ! -e $r/tpch/packed6-16threads-round17.csv ] || { echo "error: round 17 exists"; exit 1; }
tpch_round() { # <threads> <round>
  local v
  for v in $(turned $2 packed6 packed6-control e115-final); do
    QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch $1 $r/tpch/$v-$1threads-round$2.csv
  done
}
for round in $(seq 17 32); do locked tpch_round 16 $round; done
echo "extra rounds done"
