#!/usr/bin/env bash
# E128: every query of queries.tsv with ours and with DuckDB, 1 and 16 threads; sorted CSV lines are compared. Also the
# plans of both as JSON (coverage) and the wall time of each run (to plan the timing; not a result).
# Usage: correct.sh <binary in bin/> <output folder below e128/>
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e128; binary=$d/bin/$1; r=$e/$2
[ ! -e $r ] || { echo "STOP: $r exists"; exit 1; }
mkdir -p $r/out $r/plan
trap 'touch $r/DONE' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
echo "query,threads,side,status,milliseconds" > $r/runs.csv
for threads in 1 16; do
  flock 9
  while IFS=$'\t' read -r name database sql; do
    for side in ours duckdb; do
      on=true; [ $side = ours ] || on=false
      settings=(-c "SET threads = $threads" -c "SET unchained_join = $on" -c "SET unchained_aggregate = $on")
      began=$(date +%s%N)
      timeout -k 10 900 $binary -readonly -csv "$database" "${settings[@]}" -c "$sql" 2> $r/out/$name-$threads-$side.err \
        9>&- > $r/out/$name-$threads-$side.raw
      status=$?
      echo "$name,$threads,$side,$status,$((($(date +%s%N) - began) / 1000000))" >> $r/runs.csv
      LC_ALL=C sort $r/out/$name-$threads-$side.raw > $r/out/$name-$threads-$side.csv
      [ $threads = 16 ] || continue
      timeout -k 10 120 $binary -readonly -noheader -list "$database" "${settings[@]}" \
        -c "EXPLAIN (FORMAT json) ${sql}" 9>&- > $r/plan/$name-$side.json 2>&1
    done
    cmp -s $r/out/$name-$threads-ours.csv $r/out/$name-$threads-duckdb.csv || echo "differs: $name, $threads threads"
  done < $e/queries.tsv
  flock -u 9; sleep 5
done
echo "failed runs: $(awk -F, 'NR > 1 && $4 != 0' $r/runs.csv | wc -l)"
echo "correct done"
