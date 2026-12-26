#!/usr/bin/env bash
# E093, parts B and C: every shape in its own process, 6 rounds, order rotated, 1 and 16 threads.
cd ~/autoresearch/duckdb; rm -f DONE_E093BC; trap "touch ~/autoresearch/duckdb/DONE_E093BC" EXIT
r=results/e093/bc; mkdir -p $r; tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
{ date --iso-8601=seconds; uname -r; uptime; sha256sum bin/{sink,control,stable,stable-text}; } > $r/environment.txt
for threads in 1 16; do
  binaries=(sink control stable stable-text); [ $threads = 16 ] && binaries=(sink control stable); n=${#binaries[@]}
  quiet shapes-$threads
  for round in 1 2 3 4 5 6; do for ((i = 0; i < n; ++i)); do v=${binaries[$(((i + round - 1) % n))]}
    ./run_shapes_isolated.sh bin/$v $tpch $threads 5 $r/shapes-${threads}threads-$v-round$round.csv
  done; echo "$threads threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
done
