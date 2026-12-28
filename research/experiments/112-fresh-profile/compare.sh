#!/usr/bin/env bash
# E112: ten join shapes and TPC-H, with our operators on and off (DuckDB's join), packed6 and its copy, 3 rounds with 16
# and with 1 thread. The build lock is held for one part of a round, then released for 5 seconds.
cd ~/autoresearch/duckdb; r=e112/compare; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r/shapes $r/tpch
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
locked() { flock 9; until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done; echo "start $* $(date +%T)"; "$@"
  ps -eo user:32,pcpu,comm --sort=-pcpu --no-headers | awk -v me="$(id -un)" '$2 > 20 && $1 != me { print "other process:", $0 }'; flock -u 9; sleep 5; }
{ date --iso-8601=seconds; uname -r; uptime; (cd bin && sha256sum packed6 packed6-control); } > $r/environment.txt
shapes() { local order=(packed6 packed6-control); (($2 % 2)) || order=(packed6-control packed6)
  for v in "${order[@]}"; do ./run_shapes_isolated.sh bin/$v $tpch $1 5 $r/shapes/$v-$1threads-round$2.csv; done; }
queries() { local order=(packed6 packed6-control); (($2 % 2)) || order=(packed6-control packed6)
  for v in "${order[@]}"; do QUERIES="$(seq -f tpch%g -s ' ' 22)" REPETITIONS=5 ./run_total.sh bin/$v $tpch $1 $r/tpch/$v-$1threads-round$2.csv > /dev/null || echo "error: $v"; done; }
for threads in 16 1; do for round in 1 2 3; do locked shapes $threads $round; locked queries $threads $round; done; done
