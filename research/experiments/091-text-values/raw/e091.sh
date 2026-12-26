#!/usr/bin/env bash
# E091: text values in the build tuple; baseline is bin/sink (552719d).
cd ~/autoresearch/duckdb; rm -f DONE_E091; trap "touch ~/autoresearch/duckdb/DONE_E091" EXIT
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
rsync -a project-e091/ project-e061/
./build67.sh text > build67.log 2>&1; cut -c1-300 build67.log; grep -q "^0 failures" build67.log || exit 1
grep -q "^daily rc 0" build67.log || exit 1
rm -rf results/e091; mkdir -p results/e091
quiet shapes-1; ./shapes.sh e091 4 1 sink text
quiet shapes-16; ./shapes.sh e091 4 16 sink text
cp bin/sink bin/control
quiet tpch
orders=("control sink text" "sink text control" "text control sink")
for round in $(seq 1 16); do for v in ${orders[$(((round - 1) % 3))]}; do
  REPETITIONS=3 QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v ~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb 16 results/e091/both-16threads-$v-round$round.csv
done; done
echo "end $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
