#!/usr/bin/env bash
# Batch 33: export the TPC-H keys at scale factor 10 as text, convert them to raw 64-bit keys, and measure the joins (E036).
# DuckDB 1.1.3 has no BLOB export. The same export at scale factor 1 must reproduce the existing traces byte for byte;
# otherwise nothing is measured.
set -uo pipefail
q=$HOME/autoresearch/queue-2026-12-23; r=$q/results; s=$q/src/e036c; old=$HOME/autoresearch/queue-2026-12-22/traces
note() { printf '%s\t%s\t%s\n' "$1" "$2" "$(TZ=Europe/Berlin date +%T)" >> "$r/status.tsv"; }
until [ -e "$r/DONE_BATCH32" ]; do sleep 2; done
export_keys() {  # usage: export_keys <directory with tpch.duckdb> <trace file> <query>
  duckdb -readonly "$1/tpch.duckdb" -c "SET threads = 1; SET preserve_insertion_order = true; COPY ($3) TO '$1/$2.csv' (FORMAT CSV, HEADER false);" > /dev/null &&
    python3 -I -c 'import sys, numpy; numpy.fromfile(sys.argv[1], dtype=numpy.uint64, sep="\n").tofile(sys.argv[2])' "$1/$2.csv" "$1/$2.u64" && rm -f "$1/$2.csv"
}
export_all() {
  local pids=()
  export_keys "$1" orders_lineitem.build "SELECT o_orderkey FROM orders" & pids+=($!)
  export_keys "$1" orders_lineitem.probe "SELECT l_orderkey FROM lineitem" & pids+=($!)
  export_keys "$1" customer_orders.build "SELECT c_custkey FROM customer" & pids+=($!)
  export_keys "$1" customer_orders.probe "SELECT o_custkey FROM orders" & pids+=($!)
  export_keys "$1" part_lineitem.build "SELECT p_partkey FROM part" & pids+=($!)
  export_keys "$1" part_lineitem.probe "SELECT l_partkey FROM lineitem" & pids+=($!)
  export_keys "$1" orders_selective_lineitem.build "SELECT o_orderkey FROM orders WHERE o_orderdate < DATE '1995-03-15'" & pids+=($!)
  local failed=0; for p in "${pids[@]}"; do wait "$p" || failed=1; done
  ln -f "$1/orders_lineitem.probe.u64" "$1/orders_selective_lineitem.probe.u64"; return $failed
}
check=$q/traces-sf1-check; big=$q/traces-sf10; mkdir -p "$check"
export_all "$big" 2>> "$r/stderr33.txt" & bigpid=$!
(duckdb "$check/tpch.duckdb" -c "LOAD tpch; CALL dbgen(sf = 1);" > /dev/null && export_all "$check") 2>> "$r/stderr33.txt"; note sf1_export $?
wait $bigpid; note sf10_export $?
same=0; for f in "$old"/*.u64; do cmp "$f" "$check/$(basename "$f")" >> "$r/sf1_cmp.txt" 2>&1 || same=1; done; note sf1_identical $same
ls -l "$big" >> "$r/sf1_cmp.txt"
if [ $same -eq 0 ]; then
  export GLIBC_TUNABLES=glibc.malloc.hugetlb=1
  for run in 1 2 3; do
    tail -n +2 "$big/trace_manifest.csv" | while IFS=, read -r trace _ _ _ matches; do
      taskset -c 2 "$s/build/release/bench/tpch_replay_bench" "$big/$trace.build.u64" "$big/$trace.probe.u64" "$matches" > "$r/sf10-$trace-run$run.csv" 2>> "$r/stderr33.txt" < /dev/null; note "sf10b_${trace}_$run" $?
    done
  done
fi
touch "$r/DONE_BATCH33"
