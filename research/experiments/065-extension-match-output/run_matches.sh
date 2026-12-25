#!/usr/bin/env bash
# Measure joins with 1, 4 and 16 build rows per key and 8 million build rows (experiment 065).
# Usage: match_output.sh <threads> <repetitions> <output csv> <name>=<duckdb shell>...
# Output: one row per query, variant and repetition: rows_per_key,variant,repetition,seconds. The variant `duckdb` is DuckDB's own join in
# the first shell. Repetition 0 only warms up. The variants alternate, so that a slow change of the machine affects all of them.
set -euo pipefail
threads=$1; repetitions=$2; output=$3; shift 3
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; database=$work/rows.duckdb; first=${1#*=}
"$first" "$database" -c "SELECT setseed(0.42);
  CREATE TABLE build_1 AS SELECT (hash(i) >> 1)::BIGINT AS k, i AS v FROM (SELECT i::BIGINT AS i FROM range(8000000) r(i)) ORDER BY hash(i + 1);
  CREATE TABLE build_4 AS SELECT (hash(i % 2000000) >> 1)::BIGINT AS k, i AS v FROM (SELECT i::BIGINT AS i FROM range(8000000) r(i)) ORDER BY hash(i + 1);
  CREATE TABLE build_16 AS SELECT (hash(i % 500000) >> 1)::BIGINT AS k, i AS v FROM (SELECT i::BIGINT AS i FROM range(8000000) r(i)) ORDER BY hash(i + 1);
  CREATE TABLE probe_1 AS SELECT (hash(i % 8000000) >> 1)::BIGINT AS k, i AS v FROM (SELECT i::BIGINT AS i FROM range(32000000) r(i)) ORDER BY hash(i + 2);
  CREATE TABLE probe_4 AS SELECT (hash(i % 2000000) >> 1)::BIGINT AS k, i AS v FROM (SELECT i::BIGINT AS i FROM range(8000000) r(i)) ORDER BY hash(i + 2);
  CREATE TABLE probe_16 AS SELECT (hash(i % 500000) >> 1)::BIGINT AS k, i AS v FROM (SELECT i::BIGINT AS i FROM range(2000000) r(i)) ORDER BY hash(i + 2);" > /dev/null
echo "rows_per_key,variant,repetition,seconds" > "$output"
for rows in 1 4 16; do for repetition in $(seq 0 "$repetitions"); do for variant in "duckdb=$first" "$@"; do
  name=${variant%%=*}; setting=true; [ "$name" != duckdb ] || setting=false
  query="SELECT sum(p.v), sum(b.v) FROM probe_$rows p JOIN build_$rows b ON p.k = b.k;"
  # The first run of each process loads the tables into the buffer cache.
  printf 'SET threads = %s;\nSET unchained_join = %s;\n%s\n.timer on\n%s\n' "$threads" "$setting" "$query" "$query" |
    "${variant#*=}" -readonly "$database" | awk -v label="$rows,$name,$repetition" '/Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print label "," $(i + 1) }' >> "$output"
done; done; done
