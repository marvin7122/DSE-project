#!/usr/bin/env bash
# E114: TPC-H or the shapes for some binaries. The build lock is held for one round of all binaries; the order is
# rotated and turned around.
# Usage: measure.sh <result directory> <rounds> <threads list> <tpch|shapes> <binary>...
cd ~/autoresearch/duckdb; r=$1; rounds=$2; threads_list=$3; part=$4; shift 4; binaries=("$@")
[ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r; trap "touch ~/autoresearch/duckdb/$r/DONE" EXIT
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
{ date --iso-8601=seconds; uname -r; uptime; (cd bin && sha256sum "${binaries[@]}"); } > $r/environment.txt
n=${#binaries[@]}
for threads in $threads_list; do for round in $(seq $rounds); do
  k=$(( (round - 1) / 2 % n )); order=("${binaries[@]:$k}" "${binaries[@]:0:$k}")
  if ((round % 2 == 0)); then reversed=(); for ((i = n - 1; i >= 0; --i)); do reversed+=("${order[$i]}"); done; order=("${reversed[@]}"); fi
  flock 9; until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done
  echo "start threads=$threads round=$round $(date +%T) order: ${order[*]}"
  for v in "${order[@]}"; do
    out=$r/$v-${threads}threads-round$round.csv
    if [ $part = tpch ]; then
      QUERIES="$(seq -f tpch%g -s ' ' 22)" REPETITIONS=5 ./run_total.sh bin/$v $tpch $threads $out > /dev/null || echo "error: $v"
    else
      ./run_shapes_isolated.sh bin/$v $tpch $threads 5 $out || echo "error: $v"
    fi
  done
  ps -eo user:32,pcpu,comm --sort=-pcpu --no-headers | awk -v me="$(id -un)" '$2 > 20 && $1 != me { print "other process:", $0 }'
  flock -u 9; sleep 5
done; done
