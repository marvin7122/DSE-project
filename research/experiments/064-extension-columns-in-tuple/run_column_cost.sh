#!/usr/bin/env bash
# Measure joins with and without a build column in the output (experiment 064).
# Usage: run_column_cost.sh <duckdb shell> <TPC-H database> <threads> <repetitions> <output csv>
# Output: one row per run: query,column,unchained,repetition,seconds. The first run of every query only warms up.
set -euo pipefail
duckdb=$1; tpch=$2; threads=$3; repetitions=$4; output=$5; work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
"$duckdb" "$work/rows.duckdb" -c "CREATE TABLE build AS SELECT (hash(i) >> 1)::BIGINT AS k, i AS v FROM (SELECT i::BIGINT AS i FROM range(8000000) r(i)) ORDER BY hash(i + 1);
  CREATE TABLE probe AS SELECT (hash(i % 8000000) >> 1)::BIGINT AS k, i AS v FROM (SELECT i::BIGINT AS i FROM range(32000000) r(i)) ORDER BY hash(i + 2);" > /dev/null
echo "query,column,unchained,repetition,seconds" > "$output"
# measure <query name> <database> <probe column> <build column> <tables and condition>
measure() {
  { printf '.output /dev/null\nSET threads = %s;\nSELECT sum(%s), sum(%s) FROM %s;\n' "$threads" "$3" "$4" "$5"
    for repetition in $(seq 1 "$repetitions"); do for column in with without; do for setting in true false; do
      sums="sum($3)"; [ "$column" = without ] || sums="$sums, sum($4)"
      printf 'SET unchained_join = %s;\n.output\n.print @%s,%s,%s,%s\n.output /dev/null\n.timer on\nSELECT %s FROM %s;\n.timer off\n' "$setting" "$1" "$column" "$setting" "$repetition" "$sums" "$5"
    done; done; done; } | "$duckdb" -readonly "$2" 2>&1 | awk -v OFS=, '/^@/ { label = substr($0, 2) } /Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print label, $(i + 1) }' >> "$output"
}
measure unique "$work/rows.duckdb" p.v b.v "probe p JOIN build b ON p.k = b.k"
measure part_lineitem "$tpch" l_extendedprice p_retailprice "lineitem JOIN part ON l_partkey = p_partkey"
measure orders_lineitem "$tpch" l_extendedprice o_totalprice "lineitem JOIN orders ON l_orderkey = o_orderkey"
expected=$((repetitions * 12)); [ "$(($(wc -l < "$output") - 1))" = "$expected" ] || { echo "error: expected $expected rows in $output" >&2; exit 1; }
