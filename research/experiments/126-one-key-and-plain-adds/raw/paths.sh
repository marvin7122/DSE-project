#!/usr/bin/env bash
# E126: equal results of the queries that run the changed code (TPC-H SF 10, 1 and 16 threads), and evidence that the
# changed path runs: share of the samples in the changed functions (A) and the number of locked instructions (B).
cd ~/autoresearch/duckdb
e=$PWD/e126; trap 'touch $e/DONE_paths' EXIT
source e108/common.sh
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
ask() { bin/packed10 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $1"; }
run() { bin/$1 -readonly -csv $tpch -c "SET threads = $2" -c "SET unchained_join = true" -c \
  "SET unchained_aggregate = true" -c "${3%;}"; }
for spec in "e126-a 4 20 21" "e126-b 13 15 17 18"; do
  read -r binary numbers <<< "$spec"
  for n in $numbers; do
    text=$(ask $n)
    for threads in 1 16; do
      a=$(run packed10 $threads "$text" | sha256sum); b=$(run $binary $threads "$text" | sha256sum)
      [ "$a" = "$b" ] && echo "same result: $binary q$n, $threads threads" || \
        echo "DIFFERENT result: $binary q$n, $threads threads"
    done
  done
done
text=$(ask 21)
for binary in packed10 e126-a; do
  perf record -q -o $e/perf.data -F 20000 -- bin/$binary -readonly $tpch -c "SET threads = 1" -c \
    "SET unchained_join = true" -c ".output /dev/null" -c "${text%;}" -c "${text%;}" -c "${text%;}" > /dev/null 2>&1
  echo "q21, 1 thread, $binary, share of the samples:"
  perf report -i $e/perf.data --no-children --percent-limit 0.05 2>/dev/null | \
    grep -E "add_column|read_probe_tuples|PackedKeys|PhysicalRightJoin::ExecuteInternal" | cut -c1-200
done
for n in 18 13 15 17; do
  text=$(ask $n)
  for binary in packed10 e126-b; do
    for threads in 1 16; do
      perf stat -x ';' -o $e/locks.txt -e ls_locks.all -- bin/$binary -readonly $tpch -c "SET threads = $threads" -c \
        "SET unchained_aggregate = true" -c "SET unchained_join = true" -c ".output /dev/null" -c "${text%;}" \
        > /dev/null 2>&1
      echo "locked instructions q$n, $threads threads, $binary: $(grep ls_locks $e/locks.txt | cut -d';' -f1)"
    done
  done
done
rm -f $e/perf.data $e/locks.txt
flock -u 9
