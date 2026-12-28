#!/usr/bin/env bash
# E098 part 1a and 1b: sampling profiles of the 22 TPC-H queries (8 executions per process) and of the ten shapes.
source ~/autoresearch/duckdb/e112/common.sh
mkdir -p $r/data $r/report
events=cycles,ls_any_fills_from_sys.dram_io_all,ls_l1_d_tlb_miss.all_l2_miss
profile() { # <name> <frequency> <database>, statements on stdin
  perf record -q -F $2 -e $events -o $r/data/$1.data $binary -readonly $3 > /dev/null 2> $r/report/$1.err
  perf report -i $r/data/$1.data --no-children --stdio -F period,symbol 2> /dev/null | grep -E "^ +[0-9]|^# Samples" > $r/report/$1.txt
}
quiet profile; others
for threads in 16 1; do
  for number in $(seq 1 22); do
    query=$(query_of $number)
    { printf 'SET threads = %s;\nSET unchained_join = true;\nSET unchained_aggregate = true;\n.output /dev/null\n' $threads
      for _ in 1 2 3 4 5 6 7 8; do echo "${query%;};"; done; } | profile tpch$number-$threads 499 $tpch
  done
  echo "tpch $threads threads done $(date +%T)"
  flock -u 9; sleep 5; flock 9
done
for threads in 16 1; do
  executions=20; ((threads == 1)) && executions=8
  for name in "${names[@]}"; do
    { printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = %s;\nSET unchained_join = true;\n.output /dev/null\n" "$tpch" $threads
      for ((i = 0; i < executions; ++i)); do echo "${q[$name]};"; done; } | profile $name-$threads 1999 db/shapes.duckdb
  done
  echo "shapes $threads threads done $(date +%T)"
  flock -u 9; sleep 5; flock 9
done
others; echo "end profile $(date +%T)"
