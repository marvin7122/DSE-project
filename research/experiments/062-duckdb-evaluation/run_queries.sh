#!/usr/bin/env bash
# Measure every query with the unchained join on and off (experiment 062).
# Usage: run_queries.sh <duckdb shell> <database with TPC-H tables> <threads> <output csv>
# The variable QUERIES restricts the queries, for example QUERIES='orders_lineitem tpch9'; REPETITIONS sets the repetitions.
# Output: one row per query, setting and repetition: query,unchained,repetition,seconds. Repetition 0 only warms up.
set -euo pipefail
duckdb=$1; database=$2; threads=$3; output=$4; repetitions=${REPETITIONS:-5}
script=$(mktemp); trap 'rm -f "$script"' EXIT
declare -A queries=(
  [customer_orders]="SELECT sum(o_totalprice), sum(c_acctbal) FROM orders JOIN customer ON o_custkey = c_custkey"
  [part_lineitem]="SELECT sum(l_extendedprice), sum(p_retailprice) FROM lineitem JOIN part ON l_partkey = p_partkey"
  [orders_lineitem]="SELECT sum(l_extendedprice), sum(o_totalprice) FROM lineitem JOIN orders ON l_orderkey = o_orderkey"
  [filtered_orders_lineitem]="SELECT sum(l_extendedprice), sum(o_totalprice) FROM lineitem JOIN orders ON l_orderkey = o_orderkey WHERE o_orderdate < DATE '1995-03-15'"
)
names=(customer_orders part_lineitem orders_lineitem filtered_orders_lineitem)
for number in $(seq 1 22); do
  names+=("tpch$number")
  queries[tpch$number]=$("$duckdb" -noheader -list "$database" -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $number")
done
[ -z "${QUERIES:-}" ] || read -r -a names <<< "$QUERIES"
{
  echo "SET threads = $threads;"; echo ".mode csv"; echo ".headers off"
  for name in "${names[@]}"; do for repetition in $(seq 0 "$repetitions"); do for setting in true false; do
    # The settings alternate, so that a slow change of the machine affects both.
    printf '.timer off\nSET unchained_join = %s;\n.print @%s,%s,%s\n.output /dev/null\n.timer on\n%s;\n.timer off\n.output\n' "$setting" "$name" "$setting" "$repetition" "${queries[$name]%;}"
  done; done; done
} > "$script"
echo "query,unchained,repetition,seconds" > "$output"
"$duckdb" -readonly "$database" < "$script" 2>&1 | awk -v OFS=, '
  /^@/ { label = substr($0, 2); next }
  /Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print label, $(i + 1); next }
  /[Ee]rror/ { print "error: " label ": " $0 > "/dev/stderr" }' >> "$output"
expected=$(( ${#names[@]} * (repetitions + 1) * 2 ))
[ "$(($(wc -l < "$output") - 1))" = "$expected" ] || { echo "error: expected $expected rows in $output" >&2; exit 1; }
