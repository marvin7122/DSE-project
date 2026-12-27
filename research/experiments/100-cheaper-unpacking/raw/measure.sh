#!/usr/bin/env bash
# E100: join shapes (each in its own process), peak memory and TPC-H for `packed4`, its copy `control99` and `unpack`.
# The build lock is held per block, so that another agent can compile between the blocks.
cd ~/autoresearch/duckdb; rm -f e100/DONE_measure; trap "touch ~/autoresearch/duckdb/e100/DONE_measure" EXIT
r=e100/results; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r/shapes $r/tpch; tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
quiet() { flock 9; until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
release() { echo "end $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; ps -eo user:32,pcpu,comm --sort=-pcpu --no-headers | awk -v me="$(id -un)" '$2 > 20 && $1 != me { print "other process:", $0 }'; flock -u 9; sleep 5; }
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
rotated() { local round=$1; shift; local list=("$@") i; for ((i = 0; i < $#; ++i)); do echo -n "${list[$(((i + round - 1) % ${#list[@]}))]} "; done; }
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; sha256sum bin/{packed4,control99,unpack}; } > $r/environment.txt
shapes() { # <threads>
  quiet shapes-$1
  for round in 1 2 3 4 5 6; do for v in $(rotated $round packed4 control99 unpack); do
    ./run_shapes_isolated.sh bin/$v $tpch $1 5 $r/shapes/shapes-$1threads-$v-round$round.csv
  done; echo "shapes $1 threads round $round done $(date +%T)"; done
  release shapes-$1
}
shapes 16
shapes 1

quiet memory
echo "query,binary,process,max_rss_kib" > $r/memory.csv
tpch9=$(bin/packed4 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = 9")
for process in 1 2 3 4 5; do for v in $(rotated $process packed4 control99 unpack); do
  rss=$(/usr/bin/time -f %M bin/$v -readonly db/shapes.duckdb -c "ATTACH '$tpch' AS tpch (READ_ONLY)" -c "SET threads=16; SET unchained_join=true" -c "${q[dense_orders_three_columns]}" 2>&1 >/dev/null | tail -1)
  echo "dense_orders_three_columns,$v,$process,$rss" >> $r/memory.csv
  rss=$(/usr/bin/time -f %M bin/$v -readonly $tpch -c "SET threads=16; SET unchained_join=true; SET unchained_aggregate=true" -c "${tpch9%;}" 2>&1 >/dev/null | tail -1)
  echo "tpch9,$v,$process,$rss" >> $r/memory.csv
done; done
release memory

tpch_rounds() { # <threads> <rounds> <directory>
  mkdir -p $3; quiet "tpch-$1"
  for round in $(seq 1 $2); do for v in $(rotated $round packed4 control99 unpack); do
    REPETITIONS=3 QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch $1 $3/both-$1threads-$v-round$round.csv
  done; echo "tpch $1 threads round $round done $(date +%T)"; done
  release "tpch-$1"
}
tpch_rounds 16 16 $r/tpch
if ! python3 -I e100/tpch_ratios.py $r/tpch 16 16 | tee $r/tpch-16-check.txt | grep -q '^valid'; then tpch_rounds 16 16 $r/tpch-second; fi
tpch_rounds 1 4 $r/tpch
