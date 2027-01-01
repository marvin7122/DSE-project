#!/usr/bin/env bash
# E127, final measurement. Usage: timing.sh <stage>..., stages shapes, tpch and memory. Three code layouts against
# packed10 with the byte-identical copy packed10-control in every round (run_gate_copy.sh, mode layouts). run_gate holds
# the build lock per round and thread count. An aborted stage records who computes and keeps its data, to be renamed
# unread before the stage is run again.
set -euo pipefail
d=$HOME/autoresearch/duckdb
e=$d/e127
r=$e/final
mkdir -p $r
cd $r
trap 'status=$?; if ((status != 0)); then { date -u; top -b -n 2 -d 2 -c -w 220 | head -90; } > '"$r"'/abort-processes-$(date +%H%M%S).txt; fi; touch '"$e"'/DONE_timing' EXIT
base=$d/bin/packed10
new=($d/bin/e127-r1 $d/bin/e127-r2 $d/bin/e127-r3)
if [ ! -x query_gate ]; then
  ( flock 9; g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -I$e/frozen/bench \
      $e/frozen/bench/query_gate.cpp -o query_gate 9>&- ) 9>> "$HOME/autoresearch/dse-build/build.lock"
  cp $e/run_gate_copy.sh .
  awk -F, -v OFS=, '$1 == 1 && ($2 == "tpch13" || $2 == "tpch18" || $2 == "tpch21") { $3 = 60 } { print }' \
    $d/e117/plan-gate.csv > plan-tpch.csv
  { echo "threads,query,rounds,executions,measure,limit"
    cut -f1 $d/e117/shapes.tsv | while read -r name; do
      echo "1,$name,36,2,time-only,0.015"; echo "16,$name,90,10,time-only,0.03"
    done; } > plan-shapes.csv
  { date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
    (cd $d/bin && sha256sum packed10 packed10-control e127-r1 e127-r2 e127-r3); } > environment.txt
fi
for stage in "$@"; do
  { echo "$stage starts $(date --iso-8601=seconds)"; uptime; } >> environment.txt
  case $stage in
    shapes | tpch)
      queries=$d/e117/$stage.tsv
      COPY=$d/bin/packed10-control QUERY_GATE=$r/query_gate ./run_gate_copy.sh plan-$stage.csv $queries $stage layouts \
        $base "${new[@]}" ;;
    memory)
      echo "binary,query,threads,run,peak_kib" > memory.csv
      exec 9>> "$HOME/autoresearch/dse-build/build.lock"
      while IFS=$'\t' read -r name file text once; do
        flock 9
        until a=$(awk '/^cpu /{print $2+$3+$4}' /proc/stat); sleep 1; b=$(awk '/^cpu /{print $2+$3+$4}' /proc/stat)
          ((b - a < 30 * $(nproc))); do sleep 10; done
        for threads in 1 16; do for run in 1 2 3; do for binary in packed10 e127-r1 e127-r2 e127-r3; do
          /usr/bin/time -f %M -o time.txt $d/bin/$binary -readonly "$file" ${once:+-c "$once"} -c "SET threads = $threads" \
            -c "SET unchained_join = true" -c "SET unchained_aggregate = true" -c "${text%;}" < /dev/null > /dev/null 9>&-
          echo "$binary,$name,$threads,$run,$(cat time.txt)" >> memory.csv
        done; done; done
        flock -u 9
        sleep 5
      done < $d/e117/tpch.tsv
      exec 9>&- ;;
  esac
  echo "$stage done $(date --iso-8601=seconds)" >> environment.txt
  echo "stage $stage done"
done
