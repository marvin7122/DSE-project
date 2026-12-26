#!/usr/bin/env bash
# Measure the join shapes of run_shapes.sh, every shape in a DuckDB process of its own (E093).
# Usage: run_shapes_isolated.sh <duckdb shell> <TPC-H database> <threads> <repetitions> <output csv>
# Output as run_shapes.sh: query,unchained,repetition,seconds. Repetition 0 only warms up.
# Needs run_shapes.sh in the same directory (for the queries) and db/shapes.duckdb, which a run of run_shapes.sh creates.
set -euo pipefail
duckdb=$1; tpch=$2; threads=$3; repetitions=$4; output=$5; shapes=$HOME/autoresearch/duckdb/db/shapes.duckdb
source <(sed -n '/^declare -A q=(/,/^names=/p' "$(dirname "$0")/run_shapes.sh")
[ -e "$shapes" ] || { echo "error: $shapes is missing; run run_shapes.sh once" >&2; exit 1; }
echo "query,unchained,repetition,seconds" > "$output"
for name in "${names[@]}"; do
  { printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = %s;\n" "$tpch" "$threads"
    for repetition in $(seq 0 "$repetitions"); do for setting in true false; do
      printf '.timer off\nSET unchained_join = %s;\n.output\n.print @%s,%s,%s\n.output /dev/null\n.timer on\n%s;\n.timer off\n.output\n' "$setting" "$name" "$setting" "$repetition" "${q[$name]}"
    done; done; } | "$duckdb" -readonly "$shapes" 2>&1 | awk -v OFS=, '/^@/ { l = substr($0, 2) } /Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print l, $(i + 1) } /[Ee]rror/ { print > "/dev/stderr" }' >> "$output"
done
expected=$((${#names[@]} * (repetitions + 1) * 2)); [ "$(($(wc -l < "$output") - 1))" = "$expected" ] || { echo "error: expected $expected rows in $output" >&2; exit 1; }
