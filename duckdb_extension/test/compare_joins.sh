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

# compare_changes <join or aggregate> <name> <expected number of new operators> <query> <statements>
# <joins with values beside a row number before and after the statements, or empty> <threads>
# As `compare`, but on a copy of the database per setting, see changes.txt.
compare_changes() {
  local kind=$1 name=change-$2 expected=$3 query=$4 changes=$5 numbered=$6 threads=$7 setting count
  local operator="Unchained Join" before after
  local script=$4
  [ "$kind" = join ] || operator="Dense Aggregate"
  [ -z "$changes" ] || script="PREPARE compared AS $query; EXECUTE compared; $changes; EXECUTE compared"
  for setting in true false; do
    cp "$database" "$work/$name-$threads-$setting.duckdb"
    "$duckdb" -csv "$work/$name-$threads-$setting.duckdb" -c "SET threads=$threads; SET unchained_$kind=$setting; $script" > "$work/$name-$threads-$setting.csv" 2>&1 || { echo "FAILED $name: the query failed with unchained_$kind=$setting"; tail -2 "$work/$name-$threads-$setting.csv"; return; }
    rm "$work/$name-$threads-$setting.duckdb"
  done
  # The plan of a query that changes a table can only be explained on a database that can be written.
  cp "$database" "$work/$name-$threads-plan.duckdb"
  count=$("$duckdb" "$work/$name-$threads-plan.duckdb" -c "SET unchained_$kind=true; EXPLAIN $query" 2>&1 | grep -io "$operator" | wc -l)
  if [ -n "$numbered" ]; then
    # The plan of the statement that was prepared before the statements must be the new one after them.
    before=$("$duckdb" "$work/$name-$threads-plan.duckdb" -c "SET unchained_join=true; EXPLAIN (FORMAT json) $query" 2>&1 | grep -c '"Beside Row Number"')
    after=$("$duckdb" "$work/$name-$threads-plan.duckdb" -c "SET unchained_join=true; PREPARE compared AS $query; $changes; EXPLAIN (FORMAT json) EXECUTE compared" 2>&1 | grep -c '"Beside Row Number"')
    if [ "$before,$after" != "$numbered" ]; then
      echo "FAILED $name: $before,$after joins keep values beside a row number before and after, expected $numbered"
      rm "$work/$name-$threads-plan.duckdb"; return
    fi
  fi
  rm "$work/$name-$threads-plan.duckdb"
  if ! cmp -s "$work/$name-$threads-true.csv" "$work/$name-$threads-false.csv"; then
    echo "FAILED $name with $threads threads: the results differ"
  elif [ "$count" != "$expected" ]; then
    echo "FAILED $name: $count new operators in the plan, expected $expected"
  else
    echo "ok $name, $threads threads, $count new operators"
  fi
}

# compare_filters <name> <expected number of unchained joins> <expected number of filters> <query> <threads>
# As `compare`, and count the bitmaps and Bloom filters that reach the scans, see filters.txt.
compare_filters() {
  local name=$1 joins=$2 filters=$3 query=$4 threads=$5 result count
  result=$(compare join "filter-$name" "$joins" "$query" "$threads")
  [ "${result%% *}" = ok ] || { echo "$result"; return; }
  count=$("$duckdb" -readonly "$database" -c "SET threads=$threads; SET unchained_join=true; EXPLAIN (ANALYZE, FORMAT json) $query" | grep -oE 'IN (PRF|BF)\(' | wc -l)
  if [ "$filters" != any ] && [ "$count" != "$filters" ]; then
    echo "FAILED filter-$name with $threads threads: $count filters reach a scan, expected $filters"
  else
    echo "$result, $count filters"
  fi
}

# compare_having <name> <expected conditions in the aggregations> <expected filters in the plan> <query> <threads>
# Compare the results with and without dense aggregation, see having.txt. A query can start with one statement and `; `,
# which runs before it. Every run has a new sequence `calls`, to count the calls of a volatile expression. A query whose
# name starts with `error_` must fail in both runs with the same kind of error.
compare_having() {
  local name=having-$1 expected_conditions=$2 expected_filters=$3 query=$4 threads=$5 setup="" setting plan conditions filters
  local -A status
  if [[ $query == *"; "* ]]; then setup=${query%%; *}; query=${query#*; }; fi
  local run=("$duckdb" -readonly -csv "$database" -c "CREATE TEMP SEQUENCE calls" -c "SET threads=$threads; $setup")
  for setting in true false; do
    "${run[@]}" -c "SET unchained_aggregate=$setting; $query" > "$work/$name-$threads-$setting.csv" 2>&1
    status[$setting]=$?
    if [[ ${status[$setting]} != 0 && $1 != error_* ]]; then
      echo "FAILED $name: the query failed with unchained_aggregate=$setting"; tail -2 "$work/$name-$threads-$setting.csv"; return
    fi
  done
  if [[ $1 == error_* ]]; then
    for setting in true false; do
      grep -o '^[A-Za-z ]* Error' "$work/$name-$threads-$setting.csv" > "$work/$name-$threads-kind" && mv "$work/$name-$threads-kind" "$work/$name-$threads-$setting.csv"
    done
  fi
  plan=$("${run[@]}" -noheader -list -c "SET unchained_aggregate=true; EXPLAIN (FORMAT json) $query")
  conditions=$(grep -o '"Group Conditions": *"[0-9]*"' <<< "$plan" | grep -o '[0-9]*' | paste -sd+ | bc)
  filters=$(grep -o '"name": *"FILTER *"' <<< "$plan" | wc -l)
  if [ "${status[true]}" != "${status[false]}" ] || ! cmp -s "$work/$name-$threads-true.csv" "$work/$name-$threads-false.csv"; then
    echo "FAILED $name with $threads threads: the results differ"
  elif [ "$expected_conditions" != any ] && [ "${conditions:-0}" != "$expected_conditions" ]; then
    echo "FAILED $name: ${conditions:-0} conditions in the aggregations, expected $expected_conditions"
  elif [ "$expected_filters" != any ] && [ "$filters" != "$expected_filters" ]; then
    echo "FAILED $name: $filters filters in the plan, expected $expected_filters"
  else
    echo "ok $name, $threads threads, ${conditions:-0} conditions, $(($(wc -l < "$work/$name-$threads-true.csv") - 1)) rows"
  fi
}

# compare_beside_rows <name> <expected number of unchained joins> <expected number with values beside a row number>
# <query> <threads>
# As `compare`, and count the joins of the plan that keep values beside the number of a row, see beside_rows.txt.
compare_beside_rows() {
  local name=$1 joins=$2 numbered=$3 query=$4 threads=$5 result count
  result=$(compare join "beside-$name" "$joins" "$query" "$threads")
  [ "${result%% *}" = ok ] || { echo "$result"; return; }
  count=$("$duckdb" -readonly "$database" -c "SET threads=$threads; SET unchained_join=true; EXPLAIN (FORMAT json) $query" | grep -c '"Beside Row Number"')
  if [ "$numbered" != any ] && [ "$count" != "$numbered" ]; then
    echo "FAILED beside-$name with $threads threads: $count joins keep values beside a row number, expected $numbered"
  else
    echo "$result, $count beside a row number"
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
while IFS='|' read -r name conditions filters query; do
  [[ -z $name || $name == \#* ]] || for threads in 1 8; do
    while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
    compare_having "$name" "$conditions" "$filters" "$query" "$threads" >> "$results" &
    comparison_count=$((comparison_count + 1))
  done
done < "$here/having.txt"
while IFS='|' read -r kind name expected query changes numbered; do
  [[ -z $kind || $kind == \#* ]] || for threads in 1 8; do
    while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
    compare_changes "$kind" "$name" "$expected" "$query" "$changes" "$numbered" "$threads" >> "$results" &
    comparison_count=$((comparison_count + 1))
  done
done < "$here/changes.txt"
while IFS='|' read -r name joins filters query; do
  [[ -z $name || $name == \#* ]] || for threads in 1 8; do
    while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
    compare_filters "$name" "$joins" "$filters" "$query" "$threads" >> "$results" &
    comparison_count=$((comparison_count + 1))
  done
done < "$here/filters.txt"
while IFS='|' read -r name joins numbered query; do
  [[ -z $name || $name == \#* ]] || for threads in 1 8; do
    while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
    compare_beside_rows "$name" "$joins" "$numbered" "$query" "$threads" >> "$results" &
    comparison_count=$((comparison_count + 1))
  done
done < "$here/beside_rows.txt"
for number in $(seq 1 22); do
  query=$("$duckdb" -readonly -noheader -list "$database" -c "SELECT query FROM tpch_queries() WHERE query_nr = $number")
  for kind in join aggregate; do for threads in 1 8; do start "$kind" "tpch$number" any "${query%;}" "$threads"; done; done
done
wait
sort -V "$results"
ok_count=$(grep -c '^ok' "$results")
echo "$((comparison_count - ok_count)) failures"
[ "$ok_count" = "$comparison_count" ]
