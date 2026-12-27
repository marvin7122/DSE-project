#!/usr/bin/env bash
# E096: join shapes (each in its own process), TPC-H and peak memory for `blocks`, its copy `control96` and `packed`.
cd ~/autoresearch/duckdb; rm -f DONE_E096; trap "touch ~/autoresearch/duckdb/DONE_E096" EXIT
r=results/e096; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r/shapes $r/tpch $r/memory; tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
rotated() { local round=$1; shift; local list=("$@") i; for ((i = 0; i < $#; ++i)); do echo -n "${list[$(((i + round - 1) % ${#list[@]}))]} "; done; }
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; sha256sum bin/{blocks,control96,packed2}; } > $r/environment.txt
shapes() { # <threads> <rounds>
  quiet shapes-$1
  for round in $(seq 1 $2); do for v in $(rotated $round blocks control96 packed2); do
    ./run_shapes_isolated.sh bin/$v $tpch $1 5 $r/shapes/shapes-$1threads-$v-round$round.csv
  done; echo "shapes $1 threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
}
shapes 16 6
shapes 1 6

quiet memory
echo "query,binary,process,max_rss_kib" > $r/memory.csv
tpch9=$(bin/blocks -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = 9")
for process in 1 2 3 4 5; do for v in $(rotated $process blocks control96 packed2); do
  rss=$(/usr/bin/time -f %M bin/$v -readonly db/shapes.duckdb -c "ATTACH '$tpch' AS tpch (READ_ONLY)" -c "SET threads=16; SET unchained_join=true" -c "${q[dense_orders_three_columns]}" 2>&1 >/dev/null | tail -1)
  echo "dense_orders_three_columns,$v,$process,$rss" >> $r/memory.csv
  rss=$(/usr/bin/time -f %M bin/$v -readonly $tpch -c "SET threads=16; SET unchained_join=true; SET unchained_aggregate=true" -c "${tpch9%;}" 2>&1 >/dev/null | tail -1)
  echo "tpch9,$v,$process,$rss" >> $r/memory.csv
done; done

tpch_rounds() { # <threads> <rounds> <directory>
  mkdir -p $3; quiet "tpch $1 threads"
  for round in $(seq 1 $2); do for v in $(rotated $round blocks control96 packed2); do
    REPETITIONS=3 QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch $1 $3/both-$1threads-$v-round$round.csv
  done; echo "tpch $1 threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
}
tpch_rounds 16 16 $r/tpch
if ! python3 -I e096/tpch_ratios.py $r/tpch 16 16 | tee $r/tpch-16-check.txt | grep -q '^valid'; then tpch_rounds 16 16 $r/tpch-second; fi
tpch_rounds 1 4 $r/tpch
echo "end $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
