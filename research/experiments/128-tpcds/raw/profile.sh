#!/usr/bin/env bash
# E128: where the queries spend their time, for ours and for DuckDB (bin/packed11 with both replacements off).
# Per query and side: one run with EXPLAIN ANALYZE (1 thread: time of every operator) and one sampling profile per
# number of threads (as e112/prof/profile.sh). One hold of the build lock per side and kind of run.
# Usage: profile.sh
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e128; r=$e/prof; binary=$d/bin/packed11
[ ! -e $r ] || { echo "STOP: $r exists"; exit 1; }
mkdir -p $r/data $r/report $r/analyze
trap 'touch $e/DONE_profile' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
events=cycles,ls_any_fills_from_sys.dram_io_all,ls_l1_d_tlb_miss.all_l2_miss
settings() { # <side> <threads>
  local on=true; [ $1 = ours ] || on=false
  printf 'SET threads = %s;\nSET unchained_join = %s;\nSET unchained_aggregate = %s;\n' $2 $on $on
}
for side in ours duckdb; do
  flock 9
  while IFS=$'\t' read -r name database sql; do
    { settings $side 1; printf '.output /dev/null\n%s\n.output\n.mode list\n.headers off\nEXPLAIN (ANALYZE, FORMAT json) %s\n' \
        "$sql" "$sql"; } | timeout -k 10 900 $binary -readonly $database > $r/analyze/$name-$side.txt 2>&1 9>&-
  done < $e/queries.tsv
  flock -u 9; echo "analyze $side done $(date +%T)"; sleep 5
done
for threads in 16 1; do
  executions=10; ((threads == 1)) && executions=4
  for side in ours duckdb; do
    flock 9
    while IFS=$'\t' read -r name database sql; do
      key=$name-$side-$threads
      { settings $side $threads; echo '.output /dev/null'
        for ((i = 0; i < executions; ++i)); do echo "$sql"; done; } |
        timeout -k 10 900 perf record -q -F 499 -e $events -o $r/data/$key.data $binary -readonly $database \
          > /dev/null 2> $r/report/$key.err 9>&-
      timeout -k 10 300 perf report -i $r/data/$key.data --no-children --stdio -F period,symbol 2> /dev/null 9>&- |
        grep -E "^ +[0-9]|^# Samples" > $r/report/$key.txt
      rm -f $r/data/$key.data
    done < $e/queries.tsv
    flock -u 9; echo "profile $side $threads done $(date +%T)"; sleep 5
  done
done
echo "profile done"
