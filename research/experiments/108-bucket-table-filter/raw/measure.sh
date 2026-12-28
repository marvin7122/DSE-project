#!/usr/bin/env bash
# E108 stage 1: cases, ten shapes, TPC-H Q9 and Q20 and peak memory for the baseline, the control, the variants and the
# bound. Every round of all binaries holds the build lock; between rounds it is free.
cd ~/autoresearch/duckdb; source e108/common.sh; r=results/${SERIES:-e108}; [ ! -e $r/times.csv ] || { echo "error: $r/times.csv exists"; exit 1; }
mkdir -p $r/shapes $r/tpch
timed=${TIMED:-"packed4 e108-control e108-overflow e108-filter e108-unchained"}
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum $timed e108-count); } > $r/environment.txt

# One process per case and binary runs the query 6 times under EXPLAIN ANALYZE; the time is the query's `total_time`.
case_round() { # <round>
  cases | while read -r columns buckets rows match threads; do
    for v in $(rotated $1 $timed); do
      { printf 'SET threads = %s;\nSET unchained_join = true;\n' $threads
        for repetition in 0 1 2 3 4 5; do printf 'EXPLAIN (ANALYZE, FORMAT JSON) %s;\n' "$(query $columns $rows $match)"; done
      } | bin/$v -noheader -list -readonly $database 2>&1 | awk -v OFS=, -v label=$columns,$buckets,$rows,$match,$threads,$v,$1 '
        /"query": \{/ { in_query = 1 } in_query && /"total_time":/ { sub(/.*"total_time": */, ""); sub(/,.*/, ""); print label, repetition++, $0; in_query = 0 }
        /[Ee]rror:/ { print > "/dev/stderr" }' >> $r/times.csv
    done
  done
}

other_round() { # <round>
  local threads v
  for threads in 16 1; do
    for v in $(rotated $1 $timed); do
      ./run_shapes_isolated.sh bin/$v $tpch $threads 5 $r/shapes/shapes-${threads}threads-$v-round$1.csv
      REPETITIONS=3 QUERIES="tpch9 tpch20" ./run_total.sh bin/$v $tpch $threads $r/tpch/tpch-${threads}threads-$v-round$1.csv
    done
  done
}

memory_round() { # <process>
  cases | while read -r columns buckets rows match threads; do
    for v in $(rotated $1 $timed); do
      rss=$(/usr/bin/time -f %M bin/$v -readonly $database -c "SET threads=$threads; SET unchained_join=true" -c "$(query $columns $rows $match)" 2>&1 >/dev/null < /dev/null | tail -1)
      echo "$columns,$buckets,$rows,$match,$threads,$v,$1,$rss" >> $r/memory.csv
    done
  done
}

echo "columns,buckets,rows,match,threads,binary,round,repetition,seconds" > $r/times.csv
for round in 1 2 3 4; do locked case_round $round; locked other_round $round; done
echo "time rows: $(($(wc -l < $r/times.csv) - 1)) (expected $(($(cases | wc -l) * $(echo $timed | wc -w) * 24)))"
echo "columns,buckets,rows,match,threads,binary,process,max_rss_kib" > $r/memory.csv
for process in 1 2 3; do locked memory_round $process; done
echo "memory rows: $(($(wc -l < $r/memory.csv) - 1)) (expected $(($(cases | wc -l) * $(echo $timed | wc -w) * 3)))"
