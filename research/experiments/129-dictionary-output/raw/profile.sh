#!/usr/bin/env bash
# E129: what remains of the distance in queries 99, 62 and 22, 1 thread: sampled cycles by function and operator times
# of EXPLAIN ANALYZE for DuckDB (packed11 with both replacements off), packed11 and e129-a.
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e129; r=$e/prof; mkdir -p $r
trap 'touch $e/DONE_profile' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
for name in tpcds99 tpcds62 tpcds22; do
  IFS=$'\t' read -r _ database sql _ < <(awk -F'\t' -v name=$name '$1 == name' $e/all.tsv)
  executions=20; [ $name != tpcds22 ] || executions=5
  for side in duckdb packed11 e129-a; do
    binary=$d/bin/$side; on=true
    [ $side != duckdb ] || { binary=$d/bin/packed11; on=false; }
    settings=$(printf 'SET threads = 1;\nSET unchained_join = %s;\nSET unchained_aggregate = %s;\n' $on $on)
    { echo "$settings"; echo '.output /dev/null'; for ((i = 0; i < executions; ++i)); do echo "${sql%;};"; done; } |
      timeout -k 10 600 perf record -q -F 999 -e cycles -o $r/x.data $binary -readonly $database > /dev/null 2> $r/$name-$side.err 9>&-
    timeout 300 perf report -i $r/x.data --no-children --stdio -F overhead,period,symbol 2> /dev/null 9>&- |
      grep -E "^ +[0-9]|^# Samples|^# Event count" | head -60 | cut -c1-220 > $r/$name-$side.txt
    rm -f $r/x.data
    { echo "$settings"; printf '.mode list\n.headers off\nEXPLAIN (ANALYZE, FORMAT json) %s;\n' "${sql%;}"; } |
      timeout 300 $binary -readonly $database > $r/$name-$side.json 2>> $r/$name-$side.err 9>&-
  done
done
echo "profile done"
