#!/usr/bin/env bash
# E098 part 2b: 8 threads on one L3 cache, 8 threads as 4 + 4 on both, and 16 threads without taskset.
source "$(dirname "$0")/common.sh"
mkdir -p $r/l3/shapes $r/l3/tpch
queries=$(seq -f tpch%g -s ' ' 22)
quiet l3
for round in 1 2 3 4 5 6; do
  for v in $(rotated $round onel3 splitl3 plain); do
    threads=8; [ $v = plain ] && threads=16
    ./run_shapes_isolated.sh e098/duck-$v $tpch $threads 5 $r/l3/shapes/$v-round$round.csv
    REPETITIONS=3 QUERIES="$queries" ./run_total.sh e098/duck-$v $tpch $threads $r/l3/tpch/$v-round$round.csv
  done
  others; echo "l3 round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
done
echo "end l3 $(date +%T)"
