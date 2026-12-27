#!/usr/bin/env bash
# E098 part 2a: huge pages for DuckDB's allocator (shim), for glibc (tunable) and both, against the same binary without.
source "$(dirname "$0")/common.sh"
mkdir -p $r/huge/shapes $r/huge/tpch
queries=$(seq -f tpch%g -s ' ' 22)
quiet "huge 16 threads"
for round in 1 2 3 4 5 6; do
  for v in $(rotated $round plain shim glibc both); do
    ./run_shapes_isolated.sh e098/duck-$v $tpch 16 5 $r/huge/shapes/$v-16threads-round$round.csv
    REPETITIONS=3 QUERIES="$queries" ./run_total.sh e098/duck-$v $tpch 16 $r/huge/tpch/$v-16threads-round$round.csv
  done
  others; echo "16 threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
done
quiet "huge 1 thread"
for round in 1 2 3 4 5 6; do
  for v in $(rotated $round plain both); do
    ./run_shapes_isolated.sh e098/duck-$v $tpch 1 3 $r/huge/shapes/$v-1threads-round$round.csv
  done
  others; echo "1 thread round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
done
echo "end huge $(date +%T)"
