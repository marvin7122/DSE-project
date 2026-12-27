#!/usr/bin/env bash
# E099: the exact bound: plain operations (`bound`) against the current source and its copy, TPC-H with 16 threads.
cd ~/autoresearch/duckdb; rm -f e099/DONE_bound; trap "touch ~/autoresearch/duckdb/e099/DONE_bound" EXIT
r=e099/results/bound; mkdir -p $r; tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
rotated() { local round=$1; shift; local list=("$@") i; for ((i = 0; i < $#; ++i)); do echo -n "${list[$(((i + round - 1) % ${#list[@]}))]} "; done; }
quiet bound
for round in 1 2 3 4 5 6; do for v in $(rotated $round packed4 control99 bound); do
  REPETITIONS=3 QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch 16 $r/$v-round$round.csv
done; echo "round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
