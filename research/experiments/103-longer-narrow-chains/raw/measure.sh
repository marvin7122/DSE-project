#!/usr/bin/env bash
# E103: times and peak memory of the cases. Every round of all binaries holds the build lock; between rounds it is free.
cd ~/autoresearch/duckdb; source e103/common.sh; r=results/e103; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r
timed="packed4 e103-control e103-narrow128"
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum $timed); } > $r/environment.txt

# One process per case and binary runs the query 6 times under EXPLAIN ANALYZE; the time is the query's `total_time`.
time_round() { # <round>
  cases | while read -r n columns match threads; do
    for v in $(rotated $1 $timed); do
      { printf 'SET threads = %s;\nSET unchained_join = true;\n%s;\n' $threads "$settings"
        for repetition in 0 1 2 3 4 5; do printf 'EXPLAIN (ANALYZE, FORMAT JSON) %s;\n' "$(query $n $columns $match)"; done
      } | bin/$v -noheader -list -readonly $database 2>&1 | awk -v OFS=, -v label=$n,$columns,$match,$threads,$v,$1 '
        /"query": \{/ { in_query = 1 } in_query && /"total_time":/ { sub(/.*"total_time": */, ""); sub(/,.*/, ""); print label, repetition++, $0; in_query = 0 }
        /[Ee]rror:/ { print > "/dev/stderr" }' >> $r/times.csv
    done
  done
}

memory_round() { # <process>
  cases | while read -r n columns match threads; do
    for v in $(rotated $1 $timed); do
      rss=$(/usr/bin/time -f %M bin/$v -readonly $database -c "SET threads=$threads; SET unchained_join=true; $settings" -c "$(query $n $columns $match)" 2>&1 >/dev/null < /dev/null | tail -1)
      echo "$n,$columns,$match,$threads,$v,$1,$rss" >> $r/memory.csv
    done
  done
}

echo "rows,columns,match,threads,binary,round,repetition,seconds" > $r/times.csv
for round in 1 2 3 4 5 6; do locked time_round $round; done
echo "time rows: $(($(wc -l < $r/times.csv) - 1)) (expected $(($(cases | wc -l) * 3 * 36)))"
echo "rows,columns,match,threads,binary,process,max_rss_kib" > $r/memory.csv
for process in 1 2 3; do locked memory_round $process; done
echo "memory rows: $(($(wc -l < $r/memory.csv) - 1)) (expected $(($(cases | wc -l) * 9)))"
