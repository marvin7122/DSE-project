#!/usr/bin/env bash
# E102: times of the 40 cases, their peak memory and the ten shapes for `chain128`. The whole run holds the build lock.
cd ~/autoresearch/duckdb; source e102/cases.sh; r=results/e102; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r/shapes
exec 9>> $HOME/autoresearch/dse-build/build.lock; flock 9
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
timed="packed4 e101-control e101-fill50 e101-chain128"
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum $timed); } > $r/environment.txt

quiet cases
echo "rows,columns,match,threads,binary,round,repetition,seconds" > $r/times.csv
for round in 1 2 3 4 5 6; do
  for threads in 16 1; do for n in $sizes; do for columns in one three; do for match in all tenth; do
    for v in $(rotated $round $timed); do
      { printf 'SET threads = %s;\nSET unchained_join = true;\n.output /dev/null\n.timer on\n' $threads
        for repetition in 0 1 2 3 4 5; do printf '%s;\n' "$(query $n $columns $match)"; done
      } | bin/$v -readonly $database 2>&1 | awk -v OFS=, -v label=$n,$columns,$match,$threads,$v,$round '/Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print label, repetition++, $(i + 1) } /[Ee]rror/ { print > "/dev/stderr" }' >> $r/times.csv
    done
  done; done; done; done
  echo "round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
done
echo "time rows: $(($(wc -l < $r/times.csv) - 1)) (expected 5760)"

quiet memory
echo "rows,columns,match,binary,process,max_rss_kib" > $r/memory.csv
for process in 1 2 3 4 5; do for n in $sizes; do for columns in one three; do for match in all tenth; do
  for v in $(rotated $process $timed); do
    rss=$(/usr/bin/time -f %M bin/$v -readonly $database -c "SET threads=16; SET unchained_join=true" -c "$(query $n $columns $match)" 2>&1 >/dev/null | tail -1)
    echo "$n,$columns,$match,$v,$process,$rss" >> $r/memory.csv
  done
done; done; done; done
echo "memory rows: $(($(wc -l < $r/memory.csv) - 1)) (expected 400)"

tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
shapes() { # <threads> <rounds>
  quiet shapes-$1
  for round in $(seq 1 $2); do for v in $(rotated $round packed4 e101-control e101-chain128); do
    ./run_shapes_isolated.sh bin/$v $tpch $1 5 $r/shapes/shapes-$1threads-$v-round$round.csv
  done; echo "shapes $1 threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
}
shapes 16 3
shapes 1 3
echo "end $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
