#!/usr/bin/env bash
# E128: ours (bin/packed11) against DuckDB (same binary, both replacements off) on the 99 TPC-DS queries, 1 and 16
# threads, with run_gate.sh in mode each; run_gate holds the build lock for one round and number of threads.
# Usage: timing.sh main                   7 rounds of every query
#        timing.sh <name> <rounds> <threads,query>...
set -euo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e128; cd $e
run=$1; shift
trap 'touch $e/DONE_$run' EXIT
if [ ! -x query_gate ]; then
  (exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
   timeout 600 g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -Igate gate/query_gate.cpp \
     -o query_gate 9>&-)
fi
cat > duckdb <<WRAPPER
#!/bin/sh
sed -E 's/^SET (unchained_join|unchained_aggregate) = true;\$/SET \\1 = false;/' | $d/bin/packed11 "\$@"
WRAPPER
chmod +x duckdb
join='EXPLAIN SELECT count(*) FROM store_sales JOIN item ON ss_item_sk = i_item_sk;'
plan() { printf 'SET unchained_join = true;\n%s\n' "$join" | "$@" -readonly tpcds.duckdb; }
off=$(plan ./duckdb | grep -ci unchained || true); other=$(plan ./duckdb | grep -ciE 'hash.join' || true)
on=$(plan $d/bin/packed11 | grep -ci unchained || true)
echo "plan of the wrapper: $off of ours, $other of DuckDB; of packed11: $on of ours"
((off == 0 && other > 0 && on > 0)) || { echo "STOP: the wrapper does not turn ours off"; exit 1; }
{ echo "threads,query,rounds,executions,measure"
  if [ $run = main ]; then
    for n in $(seq 1 99); do echo "1,tpcds$n,7,2,time-only,0.04"; echo "16,tpcds$n,7,5,time-only,0.06"; done
  else
    rounds=$1; shift
    for key; do
      if [ ${key%,*} = 1 ]; then echo "$key,$rounds,2,time-only,0.04"; else echo "$key,$rounds,5,time-only,0.06"; fi
    done
  fi; } > plan-$run.csv
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
  (cd ../bin && sha256sum packed11); } > environment-$run.txt
timeout -k 30 14400 gate/run_gate.sh plan-$run.csv queries.tsv $run each $e/duckdb $d/bin/packed11
./query_gate judge $run/times.csv $run/cycles.csv $run/plan.csv duckdb packed11 > judge-$run.txt || true
./query_gate summary $run/times.csv duckdb packed11 > summary-$run.txt
date --iso-8601=seconds >> environment-$run.txt
echo "$run done"
