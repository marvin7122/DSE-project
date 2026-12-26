#!/usr/bin/env bash
# E094: join shapes (each in its own process), page faults, peak memory and TPC-H for `sink`, `control` and `blocks`.
cd ~/autoresearch/duckdb; rm -f DONE_E094; trap "touch ~/autoresearch/duckdb/DONE_E094" EXIT
r=results/e094; mkdir -p $r/faults $r/shapes $r/tpch $r/memory; tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
binaries=(sink control blocks)
rotated() { local i; for ((i = 0; i < 3; ++i)); do echo -n "${binaries[$(((i + $1 - 1) % 3))]} "; done; }
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; sha256sum bin/{sink,control,blocks}; } > $r/environment.txt
for threads in 1 16; do
  quiet shapes-$threads
  for round in 1 2 3 4 5 6; do for v in $(rotated $round); do
    ./run_shapes_isolated.sh bin/$v $tpch $threads 5 $r/shapes/shapes-${threads}threads-$v-round$round.csv
  done; echo "shapes $threads threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
done

quiet faults
echo "shape,binary,process,repetition,page_faults" > $r/faults.csv
for process in 1 2 3 4 5 6; do for name in dense_orders_three_columns sparse_one_null; do for v in sink blocks; do
  d=$r/faults/$name-$v-$process; mkdir -p $d
  { printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = 1;\n" "$tpch"
    for repetition in 0 1 2 3 4 5; do for setting in true false; do
      printf 'SET unchained_join = %s;\n.output /dev/null\n' $setting
      [ $setting = true ] && printf '.shell bash e093/counters.sh on %s $PPID %s\n' $d $repetition
      printf '%s;\n' "${q[$name]}"
      [ $setting = true ] && printf '.shell bash e093/counters.sh off %s $PPID %s\n' $d $repetition
      printf '.output\n'
    done; done; } | bin/$v -readonly db/shapes.duckdb > /dev/null
  for repetition in 1 2 3 4 5; do echo "$name,$v,$process,$repetition,$(awk -F, '$3 == "page-faults" { print $1 }' $d/$repetition.perf)" >> $r/faults.csv; done
  rm -rf $d
done; done; done

quiet memory
echo "query,binary,process,max_rss_kib" > $r/memory.csv
tpch9=$(bin/sink -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = 9")
for process in 1 2 3 4 5; do for v in $(rotated $process); do
  rss=$(/usr/bin/time -f %M bin/$v -readonly db/shapes.duckdb -c "ATTACH '$tpch' AS tpch (READ_ONLY)" -c "SET threads=16; SET unchained_join=true" -c "${q[dense_orders_three_columns]}" 2>&1 >/dev/null | tail -1)
  echo "dense_orders_three_columns,$v,$process,$rss" >> $r/memory.csv
  rss=$(/usr/bin/time -f %M bin/$v -readonly $tpch -c "SET threads=16; SET unchained_join=true; SET unchained_aggregate=true" -c "${tpch9%;}" 2>&1 >/dev/null | tail -1)
  echo "tpch9,$v,$process,$rss" >> $r/memory.csv
done; done

tpch_rounds() { # <threads> <rounds> <directory>
  mkdir -p $3; quiet "tpch $1 threads"
  for round in $(seq 1 $2); do for v in $(rotated $round); do
    REPETITIONS=3 QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch $1 $3/both-$1threads-$v-round$round.csv
  done; echo "tpch $1 threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
}
tpch_rounds 16 16 $r/tpch
if ! python3 -I e094/tpch_ratios.py $r/tpch 16 16 | tee $r/tpch-16-check.txt | grep -q '^valid'; then tpch_rounds 16 16 $r/tpch-second; fi
tpch_rounds 1 4 $r/tpch
echo "end $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
