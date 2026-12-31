#!/usr/bin/env bash
# E120 stage 1: the candidate's three code layouts (e119-r1 to r3, E119's source) against the baseline e116-f1 on the
# 88 queries by the per-query gate, then the results against DuckDB's and the peak memory.
set -euo pipefail
cd ~/autoresearch/duckdb
QUERY_GATE=$PWD/e120/query_gate QUERY_GATE_CAPS="100 1000" ./e120/run_gate.sh e120/plan-stage1.csv e120/queries.tsv e120/stage1 layouts \
  bin/e116-f1 bin/e119-r1 bin/e119-r2 bin/e119-r3
e120/query_gate judge e120/stage1/times.csv e120/stage1/cycles.csv e120/stage1/plan.csv e116-f1 e119-r1 e119-r2 \
  e119-r3 > e120/stage1/judge.txt || true
SERIES=e120 CHECKED="e116-f1 e119-r1 e119-r2 e119-r3" ./e108/check.sh
# The peak memory of every case, 3 processes per binary, one hold of the lock per process round.
source e108/common.sh
memory_round() { # <process>
  local columns buckets rows match threads v rss
  cases | while read -r columns buckets rows match threads; do
    for v in $(rotated "$1" e116-f1 e119-r1); do
      rss=$(/usr/bin/time -f %M bin/$v -readonly $database -c "SET threads=$threads; SET unchained_join=true" \
        -c "$(query $columns $rows $match)" 2>&1 >/dev/null < /dev/null | tail -1)
      echo "$columns,$buckets,$rows,$match,$threads,$v,$1,$rss" >> e120/stage1/memory.csv
    done
  done
}
echo "columns,buckets,rows,match,threads,binary,process,max_rss_kib" > e120/stage1/memory.csv
for process in 1 2 3; do locked memory_round $process; done
python3 -I e120/analyze.py e120/stage1 | tee e120/stage1/result.txt
