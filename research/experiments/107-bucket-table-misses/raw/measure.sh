#!/usr/bin/env bash
# E107 part 1, step 3: the bucket table against a build that always uses the unchained table. Every round of all
# binaries holds the build lock; between rounds it is free.
cd ~/autoresearch/duckdb; source e107/common.sh; r=results/e107; [ ! -e $r/times.csv ] || { echo "error: $r/times.csv exists"; exit 1; }
timed="packed4 e107-control e107-unchained"
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum $timed e107-count); } > $r/environment.txt

# The count build runs every case once: the table that is built and how many rows reach it.
count_cases() {
  cases | while read -r kind n columns match threads; do
    echo "@ $kind $n $columns $match threads=$threads"
    bin/e107-count -readonly $database -c "SET threads=$threads; SET unchained_join=true" -c ".output /dev/null" -c "$(query $kind $n $columns $match)" 2>&1 < /dev/null | grep -E "^E107|rror"
  done > $r/case-count.txt
}

# One process per case and binary runs the query 6 times under EXPLAIN ANALYZE; the time is the query's `total_time`.
time_round() { # <round>
  cases | while read -r kind n columns match threads; do
    for v in $(rotated $1 $timed); do
      { printf 'SET threads = %s;\nSET unchained_join = true;\n' $threads
        for repetition in 0 1 2 3 4 5; do printf 'EXPLAIN (ANALYZE, FORMAT JSON) %s;\n' "$(query $kind $n $columns $match)"; done
      } | bin/$v -noheader -list -readonly $database 2>&1 | awk -v OFS=, -v label=$kind,$n,$columns,$match,$threads,$v,$1 '
        /"query": \{/ { in_query = 1 } in_query && /"total_time":/ { sub(/.*"total_time": */, ""); sub(/,.*/, ""); print label, repetition++, $0; in_query = 0 }
        /[Ee]rror:/ { print > "/dev/stderr" }' >> $r/times.csv
    done
  done
}

locked count_cases
echo "kind,rows,columns,match,threads,binary,round,repetition,seconds" > $r/times.csv
for round in 1 2 3 4; do locked time_round $round; done
echo "time rows: $(($(wc -l < $r/times.csv) - 1)) (expected $(($(cases | wc -l) * 3 * 24)))"
