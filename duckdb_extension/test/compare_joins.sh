#!/usr/bin/env bash
# Run queries with the operators of the extension and with DuckDB's own ones and compare the results. Every query of
# joins.txt and aggregates.txt must also show the expected number of new operators in its plan, so that an operator that
# is not replaced is noticed.
# Four comparisons run at the same time, or as many as the variable JOBS says; this script does not measure time.
# Usage: compare_joins.sh <duckdb shell> <work directory>
set -uo pipefail
duckdb=$1; work=$2; here=$(cd "$(dirname "$0")" && pwd); mkdir -p "$work"; jobs=${JOBS:-4}; results=$work/results.txt; : > "$results"
database=$work/test.duckdb
[ -e "$database" ] || "$duckdb" "$database" < "$here/create_tables.sql" || exit 2

# compare <join or aggregate> <name> <expected number of new operators, or "any"> <query> <threads>
# With "join", dense aggregation stays off; with "aggregate", only the aggregation changes.
compare() {
  local kind=$1 name=$1-$2 expected=$3 query=$4 threads=$5 setting count operator="Unchained Join"
  [ "$kind" = join ] || operator="Dense Aggregate"
  for setting in true false; do
    "$duckdb" -readonly -csv "$database" -c "SET threads=$threads; SET unchained_$kind=$setting; $query" > "$work/$name-$threads-$setting.csv" 2>&1 || { echo "FAILED $name: the query failed with unchained_$kind=$setting"; tail -2 "$work/$name-$threads-$setting.csv"; return; }
  done
  count=$("$duckdb" -readonly "$database" -c "SET unchained_$kind=true; EXPLAIN $query" | grep -io "$operator" | wc -l)
  if ! cmp -s "$work/$name-$threads-true.csv" "$work/$name-$threads-false.csv"; then
    echo "FAILED $name with $threads threads: the results differ"
  elif [ "$expected" != any ] && [ "$count" != "$expected" ]; then
    echo "FAILED $name: $count new operators in the plan, expected $expected"
  else
    echo "ok $name, $threads threads, $count new operators, $(($(wc -l < "$work/$name-$threads-true.csv") - 1)) rows"
  fi
}

# Start `compare` with the arguments in the background once fewer than `jobs` comparisons run.
start() {
  while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
  compare "$@" >> "$results" &
  comparison_count=$((comparison_count + 1))
}

comparison_count=0
for kind in join aggregate; do
  while IFS='|' read -r name expected query; do
    [[ -z $name || $name == \#* ]] || for threads in 1 8; do start "$kind" "$name" "$expected" "$query" "$threads"; done
  done < "$here/${kind}s.txt"
done
for number in $(seq 1 22); do
  query=$("$duckdb" -readonly -noheader -list "$database" -c "SELECT query FROM tpch_queries() WHERE query_nr = $number")
  for kind in join aggregate; do for threads in 1 8; do start "$kind" "tpch$number" any "${query%;}" "$threads"; done; done
done
wait
sort -V "$results"
ok_count=$(grep -c '^ok' "$results")
echo "$((comparison_count - ok_count)) failures"
[ "$ok_count" = "$comparison_count" ]
