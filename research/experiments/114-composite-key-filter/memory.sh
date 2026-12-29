#!/usr/bin/env bash
# E114: peak memory (largest resident set, KiB) of queries 9 and 20, three runs per binary and number of threads.
cd ~/autoresearch/duckdb; r=e114/memory.csv
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
echo "binary,query,threads,run,peak_kib" > $r
for n in 9 20; do
  query=$(bin/packed6 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $n")
  for threads in 1 16; do for run in 1 2 3; do
    for v in packed6 packed6-control e114-f1 e114-base2 e114-f2 e114-base3 e114-f3; do
      /usr/bin/time -f %M -o e114/time.txt bin/$v -readonly $tpch -c "SET threads = $threads" -c "SET unchained_join = true" -c "SET unchained_aggregate = true" -c "${query%;}" > /dev/null || echo "error: $v q$n"
      echo "$v,$n,$threads,$run,$(cat e114/time.txt)" >> $r
    done
  done; done
done
