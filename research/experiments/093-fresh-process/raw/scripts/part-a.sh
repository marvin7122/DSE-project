#!/usr/bin/env bash
# E093, part A: `dense_orders_three_columns` alone (a), after `sparse_text` (b) and after all shapes (c), one thread.
# First 6 rounds of times without any instrument, then 6 rounds with `perf stat` and memory samples.
cd ~/autoresearch/duckdb; rm -f DONE_E093A; trap "touch ~/autoresearch/duckdb/DONE_E093A" EXIT
r=results/e093/a; mkdir -p $r/counters; tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
target=dense_orders_three_columns
statements() { # <arrangement: a, b or c> <counter directory or empty>
  local list name repetition setting
  case $1 in a) list=($target) ;; b) list=(sparse_text $target) ;; c) list=("${names[@]}") ;; esac
  printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = 1;\n" "$tpch"
  for name in "${list[@]}"; do for repetition in 0 1 2 3 4 5; do for setting in true false; do
    local count=; [ -n "$2" ] && [ $name = $target ] && [ $setting = true ] && count=$2
    printf '.timer off\nSET unchained_join = %s;\n.output\n.print @%s,%s,%s\n.output /dev/null\n' $setting $name $setting $repetition
    [ -n "$count" ] && printf '.shell bash e093/counters.sh on %s $PPID %s\n' $count $repetition
    printf '.timer on\n%s;\n.timer off\n' "${q[$name]}"
    [ -n "$count" ] && printf '.shell bash e093/counters.sh off %s $PPID %s\n' $count $repetition
    printf '.output\n'
  done; done; done
}
run() { # <arrangement> <binary> <csv> <counter directory or empty>
  echo "query,unchained,repetition,real,user,sys" > $3
  statements $1 "$4" | bin/$2 -readonly db/shapes.duckdb 2>&1 | awk -v OFS=, '/^@/ { l = substr($0, 2) } /Run Time/ { print l, $5, $7, $9 } /[Ee]rror/ { print > "/dev/stderr" }' >> $3
}
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; } > $r/environment.txt
runs=(a:sink b:sink c:sink a:text c:text)
for kind in times counters; do
  quiet $kind
  for round in 1 2 3 4 5 6; do for i in 0 1 2 3 4; do
    x=${runs[$(((i + round - 1) % 5))]}; a=${x%:*}; v=${x#*:}
    if [ $kind = times ]; then run $a $v $r/$a-$v-round$round.csv ""
    else d=$r/counters/$a-$v-round$round; mkdir -p $d; run $a $v $d/times.csv $d; rm -f $d/ctl $d/ack $d/*.pid; fi
  done; echo "$kind round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
done
