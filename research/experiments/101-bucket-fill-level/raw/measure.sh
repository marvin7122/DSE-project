#!/usr/bin/env bash
# E101: shapes (each in its own process), TPC-H, peak memory and the clue for `packed4`, its copy and the variants.
# The caller holds the build lock.
cd ~/autoresearch/duckdb; e=e101; r=results/e101; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r/shapes $r/tpch $r/memory
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
rotated() { local round=$1; shift; local list=("$@") i; for ((i = 0; i < $#; ++i)); do echo -n "${list[$(((i + round - 1) % ${#list[@]}))]} "; done; }
timed="packed4 e101-control e101-fill25 e101-fill50"
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum $timed e101-chain128); } > $r/environment.txt
shapes() { # <threads> <rounds>
  quiet shapes-$1
  for round in $(seq 1 $2); do for v in $(rotated $round $timed); do
    ./run_shapes_isolated.sh bin/$v $tpch $1 5 $r/shapes/shapes-$1threads-$v-round$round.csv
  done; echo "shapes $1 threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
}
shapes 16 6
shapes 1 6

quiet memory
echo "query,binary,process,max_rss_kib" > $r/memory/memory.csv
tpch9=$(bin/packed4 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = 9")
for process in 1 2 3 4 5; do for v in $(rotated $process $timed); do
  for name in sparse_three_columns dense_orders_three_columns; do
    rss=$(/usr/bin/time -f %M bin/$v -readonly db/shapes.duckdb -c "ATTACH '$tpch' AS tpch (READ_ONLY)" -c "SET threads=16; SET unchained_join=true" -c "${q[$name]}" 2>&1 >/dev/null | tail -1)
    echo "$name,$v,$process,$rss" >> $r/memory/memory.csv
  done
  rss=$(/usr/bin/time -f %M bin/$v -readonly $tpch -c "SET threads=16; SET unchained_join=true; SET unchained_aggregate=true" -c "${tpch9%;}" 2>&1 >/dev/null | tail -1)
  echo "tpch9,$v,$process,$rss" >> $r/memory/memory.csv
done; done

tpch_rounds() { # <threads> <rounds> <directory>
  mkdir -p $3; quiet "tpch $1 threads"
  for round in $(seq 1 $2); do for v in $(rotated $round $timed); do
    REPETITIONS=3 QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch $1 $3/both-$1threads-$v-round$round.csv
  done; echo "tpch $1 threads round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
}
tpch_rounds 16 16 $r/tpch
if ! python3 -I $e/analyze.py tpch $r/tpch 16 16 | tee $r/tpch-16-check.txt | grep -q '^control valid'; then tpch_rounds 16 16 $r/tpch-second; fi
tpch_rounds 1 4 $r/tpch

# The clue: build sides that the current source refuses. One process per case, 5 timed executions.
quiet clue
echo "rows,columns,threads,binary,round,repetition,seconds" > $r/clue.csv
for round in 1 2 3 4; do for rows in 720720 786000 1500000; do for threads in 1 16; do for columns in one three; do
  select="sum(p.v), sum(b.v)"; [ $columns = one ] || select="sum(p.v), sum(b.v), sum(b.v2), sum(b.v3)"
  for v in $(rotated $round $timed e101-chain128); do
    { printf "ATTACH 'db/shapes.duckdb' AS s (READ_ONLY);\nCREATE TEMP TABLE b AS SELECT * FROM s.build LIMIT %s;\nSET threads = %s;\nSET unchained_join = true;\n.output /dev/null\n" $rows $threads
      for repetition in 0 1 2 3 4 5; do printf '.timer on\nSELECT %s FROM s.probe p JOIN b ON p.k = b.k;\n.timer off\n' "$select"; done | sed "s/^.timer on/.output\n.print @$rows,$columns,$threads,$v,$round\n.output \/dev\/null\n.timer on/"
    } | bin/$v 2>&1 | awk -v OFS=, '/^@/ { l = substr($0, 2); n = 0 } /Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print l, n++, $(i + 1) } /[Ee]rror/ { print > "/dev/stderr" }' >> $r/clue.csv
  done
done; done; done; done
echo "clue rows: $(($(wc -l < $r/clue.csv) - 1)) (expected 1440)"
echo "end $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
