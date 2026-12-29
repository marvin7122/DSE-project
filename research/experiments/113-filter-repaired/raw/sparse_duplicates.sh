#!/usr/bin/env bash
# E113, added after stage 2 failed: where does `sparse_duplicates` lose its time with 1 thread? Counters and samples of
# packed6 and e113-f3, one execution per process, under the build lock. A diagnosis, not a repeat of the measurement.
cd ~/autoresearch/duckdb; source e108/common.sh; r=results/e113-diagnosis; mkdir -p $r
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
diagnose() {
  local v process
  echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[sparse_duplicates]};" > e113/query.sql
  echo "binary,process,event,value" > $r/counts.csv
  for process in 1 2 3 4 5; do
    for v in $(rotated $process packed6 e113-f3); do
      perf stat -x , -o e113/counts.txt -e task-clock,cycles:u,cycles:k,instructions:u,branch-misses:u,L1-dcache-load-misses:u,page-faults -- bin/$v -readonly db/shapes.duckdb < e113/query.sql > /dev/null 2>&1
      awk -F, -v OFS=, -v label=$v,$process '$1 ~ /^[0-9]/ { print label, $3, $1 }' e113/counts.txt >> $r/counts.csv
    done
  done
  : > $r/symbols.txt
  for v in packed6 e113-f3; do
    echo "== $v" >> $r/symbols.txt
    perf record -o e113/samples.data -e cycles:u -F 20000 -- bin/$v -readonly db/shapes.duckdb < e113/query.sql > /dev/null 2>&1
    perf report -i e113/samples.data --no-children -n -g none --percent-limit 3 2> /dev/null | grep -v "^#" | grep . | cut -c1-260 >> $r/symbols.txt
    perf report -i e113/samples.data 2> /dev/null | grep -E "^# (Samples|Event count)" >> $r/symbols.txt
    rm -f e113/samples.data
  done
}
locked diagnose
echo "diagnosed"
