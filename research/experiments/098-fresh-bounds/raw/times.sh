#!/usr/bin/env bash
# E098 part 1c and 1d: every TPC-H query with the settings off and on, and the time and rows of every operator.
source "$(dirname "$0")/common.sh"
mkdir -p $r/times $r/explain
queries=$(seq -f tpch%g -s ' ' 22)
quiet times; others
for round in 1 2 3; do REPETITIONS=5 QUERIES="$queries" ./run_total.sh $binary $tpch 16 $r/times/both-16threads-round$round.csv; done
REPETITIONS=3 QUERIES="$queries" ./run_total.sh $binary $tpch 1 $r/times/both-1threads-round1.csv
echo "times done $(date +%T)"
for number in $(seq 1 22); do
  query=$(query_of $number)
  for setting in true false; do
    # The first execution warms the buffer pool; the profile is of the second one.
    $binary -readonly $tpch -c "SET threads = 1; SET unchained_join = $setting; SET unchained_aggregate = $setting" -c ".output /dev/null" -c "${query%;}" \
      -c "PRAGMA enable_profiling = 'json'" -c "PRAGMA profiling_output = '$r/explain/tpch$number-$setting.json'" -c "${query%;}" > /dev/null
  done
done
others; echo "end times $(date +%T)"
