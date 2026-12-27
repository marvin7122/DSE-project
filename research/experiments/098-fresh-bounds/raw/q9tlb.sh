#!/usr/bin/env bash
# E098, added after the profile: do the data TLB misses of our probe in query 9 with one thread come from small pages? The same
# query with glibc's huge pages: samples of the data TLB misses (one recording each) and 6 alternating timed rounds.
source "$(dirname "$0")/common.sh"
mkdir -p $r/q9tlb
quiet q9tlb; others
query=$(query_of 9)
for v in plain glibc; do
  { printf 'SET threads = 1;\nSET unchained_join = true;\nSET unchained_aggregate = true;\n.output /dev/null\n'; for _ in 1 2 3 4 5 6 7 8; do echo "${query%;};"; done; } |
    perf record -q -F 999 -e cycles,ls_l1_d_tlb_miss.all_l2_miss -o $r/data/q9tlb-$v.data e098/duck-$v -readonly $tpch > /dev/null 2>&1
  perf report -i $r/data/q9tlb-$v.data --no-children --stdio -F period,symbol 2> /dev/null | grep -E "^ +[0-9]|^# Samples|Event count" > $r/q9tlb/$v.txt
done
for round in 1 2 3 4 5 6; do for v in $(rotated $round plain glibc); do
  REPETITIONS=3 QUERIES=tpch9 ./run_total.sh e098/duck-$v $tpch 1 $r/q9tlb/$v-round$round.csv
done; done
others; echo "end q9tlb $(date +%T)"
