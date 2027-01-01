#!/usr/bin/env bash
# E129: peak resident memory of every query that builds a dictionary, 3 runs per binary, 1 and 16 threads.
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e129; cd $e
trap 'touch $e/DONE_memory' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
{ awk -F, '$6 > 0 { print $1 }' checks/results-1.csv checks/results-16.csv; } | sort -uV > memory-queries.txt
echo "query,threads,binary,run,kilobytes" > memory.csv
for threads in 1 16; do
  flock 9
  while read -r name; do
    IFS=$'\t' read -r _ database sql setup < <(awk -F'\t' -v name=$name '$1 == name' all.tsv)
    for run in 1 2 3; do
      for v in packed11 e129-a e129-b e129-r1 e129-r2; do
        command time -f %M -o peak timeout -k 10 900 $d/bin/$v -readonly "$database" ${setup:+-c "$setup"} -c "SET threads = $threads" \
          -c "SET unchained_join = true" -c "SET unchained_aggregate = true" -c ".output /dev/null" -c "${sql%;}" > /dev/null 2>&1 9>&-
        echo "$name,$threads,$v,$run,$(tail -1 peak)" >> memory.csv
      done
    done
  done < memory-queries.txt
  flock -u 9; sleep 5
done
echo "memory done"
