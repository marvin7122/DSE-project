#!/usr/bin/env bash
# E124: sampling profiles of ours (bin/packed10): the 22 TPC-H queries (8 executions per process) and the ten shapes, as
# e112/prof/profile.sh. One hold of the build lock per group and number of threads.
set -uo pipefail
cd ~/autoresearch/duckdb
trap 'touch ~/autoresearch/duckdb/e124/DONE_profile' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
r=e124/prof; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r/data $r/report
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
binary=$PWD/bin/packed10
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
query_of() { $binary -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $1"; }
ticks=$(getconf CLK_TCK)
busy() { local l u n s i w q r st rest; read -r l u n s i w q r st rest < /proc/stat; echo $(((u + n + s + q + r + \
  st) * 1000 / ticks)); }
quiet() { local a b; while a=$(busy); sleep 1; b=$(busy); ((b - a >= 30 * $(nproc))); do sleep 10; done; echo \
  "start $1 $(date +%T)"; }
events=cycles,ls_any_fills_from_sys.dram_io_all,ls_l1_d_tlb_miss.all_l2_miss
profile() { # <name> <frequency> <database>, statements on stdin
  perf record -q -F $2 -e $events -o $r/data/$1.data $binary -readonly $3 > /dev/null 2> $r/report/$1.err
  perf report -i $r/data/$1.data --no-children --stdio -F period,symbol 2> /dev/null | grep -E "^ +[0-9]|^# Samples" \
    > $r/report/$1.txt
}
for threads in 16 1; do
  flock 9; quiet "tpch $threads"
  for number in $(seq 1 22); do
    query=$(query_of $number)
    { printf 'SET threads = %s;\nSET unchained_join = true;\nSET unchained_aggregate = true;\n.output /dev/null\n' \
      $threads
      for _ in 1 2 3 4 5 6 7 8; do echo "${query%;};"; done; } | profile tpch$number-$threads 499 $tpch
  done
  echo "tpch $threads threads done $(date +%T)"
  flock -u 9; sleep 5
done
for threads in 16 1; do
  executions=20; ((threads == 1)) && executions=8
  flock 9; quiet "shapes $threads"
  for name in "${names[@]}"; do
    { printf \
      "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = %s;\nSET unchained_join = true;\
\nSET unchained_aggregate = true;\n.output /dev/null\n" "$tpch" $threads
      for ((i = 0; i < executions; ++i)); do echo "${q[$name]};"; done; } | profile $name-$threads 1999 db/shapes.duckdb
  done
  echo "shapes $threads threads done $(date +%T)"
  flock -u 9; sleep 5
done
python3 -I e124/v/research/experiments/112-fresh-profile/analyze_profile.py $r/report > e124/profile.txt
echo "profile done"
