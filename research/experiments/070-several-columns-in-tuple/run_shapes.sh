#!/usr/bin/env bash
# Measure joins of different shapes with DuckDB's join and with the unchained join.
# Usage: run_shapes.sh <duckdb shell> <TPC-H database> <threads> <repetitions> <output csv>
# Output: one row per run: query,unchained,repetition,seconds. Repetition 0 only warms up. Creates db/shapes.duckdb on first use.
set -euo pipefail
duckdb=$1; tpch=$2; threads=$3; repetitions=$4; output=$5; shapes=$HOME/autoresearch/duckdb/db/shapes.duckdb
# `spread` maps a number to a unique-looking key from the whole range of 63 bits. The build side has 8 million rows.
[ -e "$shapes" ] || "$duckdb" "$shapes" -c "
  CREATE MACRO spread(x) AS (hash(x) >> 1)::BIGINT;
  CREATE TABLE build AS SELECT spread(i) AS k, i AS v, i * 3 AS v2, i * 5 AS v3, CASE WHEN i <> 77 THEN i END AS one_null,
    'text of row ' || i AS s, (hash(i + 5) % 1000000)::BIGINT AS dense_dup, spread((hash(i + 5) % 1000000)::BIGINT) AS sparse_dup,
    floor(1000000 * power((hash(i + 6) % 1000000) / 1e6, 4))::BIGINT AS skewed FROM (SELECT i::BIGINT AS i FROM range(8000000) r(i)) ORDER BY hash(i + 1);
  CREATE TABLE probe AS SELECT spread(i % 8000000) AS k, spread(i % 80000000) AS rare, i AS v, (hash(i + 9) % 1000000)::BIGINT AS g
    FROM (SELECT i::BIGINT AS i FROM range(32000000) r(i)) ORDER BY hash(i + 2);
  CREATE TABLE small_probe AS SELECT g, spread(g) AS sparse_g, v FROM probe LIMIT 4000000;" > /dev/null
declare -A q=(
  [sparse_one_column]="SELECT sum(p.v), sum(b.v) FROM probe p JOIN build b ON p.k = b.k"
  [sparse_one_null]="SELECT sum(p.v), sum(b.one_null) FROM probe p JOIN build b ON p.k = b.k"
  [sparse_three_columns]="SELECT sum(p.v), sum(b.v), sum(b.v2), sum(b.v3) FROM probe p JOIN build b ON p.k = b.k"
  [sparse_text]="SELECT sum(p.v), sum(length(b.s)) FROM probe p JOIN build b ON p.k = b.k"
  [sparse_ten_percent_match]="SELECT sum(p.v), sum(b.v) FROM probe p JOIN build b ON p.rare = b.k"
  [sparse_duplicates]="SELECT sum(p.v), sum(b.v) FROM small_probe p JOIN build b ON p.sparse_g = b.sparse_dup"
  [dense_duplicates]="SELECT sum(p.v), sum(b.v) FROM small_probe p JOIN build b ON p.g = b.dense_dup"
  [dense_skewed]="SELECT sum(p.v), sum(b.v) FROM small_probe p JOIN build b ON p.g = b.skewed"
  [dense_three_columns]="SELECT sum(l_extendedprice), sum(p_retailprice), sum(p_size), sum(length(p_brand)) FROM tpch.lineitem JOIN tpch.part ON l_partkey = p_partkey"
  [dense_orders_three_columns]="SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey"
)
names=(sparse_one_column sparse_one_null sparse_three_columns sparse_text sparse_ten_percent_match sparse_duplicates dense_duplicates dense_skewed dense_three_columns dense_orders_three_columns)
echo "query,unchained,repetition,seconds" > "$output"
{ printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = %s;\n" "$tpch" "$threads"
  for name in "${names[@]}"; do for repetition in $(seq 0 "$repetitions"); do for setting in true false; do
    printf '.timer off\nSET unchained_join = %s;\n.output\n.print @%s,%s,%s\n.output /dev/null\n.timer on\n%s;\n.timer off\n.output\n' "$setting" "$name" "$setting" "$repetition" "${q[$name]}"
  done; done; done; } | "$duckdb" -readonly "$shapes" 2>&1 | awk -v OFS=, '/^@/ { l = substr($0, 2) } /Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print l, $(i + 1) } /[Ee]rror/ { print > "/dev/stderr" }' >> "$output"
expected=$((${#names[@]} * (repetitions + 1) * 2)); [ "$(($(wc -l < "$output") - 1))" = "$expected" ] || { echo "error: expected $expected rows in $output" >&2; exit 1; }
