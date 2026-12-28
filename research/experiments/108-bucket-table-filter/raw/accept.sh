#!/usr/bin/env bash
# E108: the count build runs every case once, and every build side 5 more times with each thread count: which table is
# built and how many rows reach it. All runs must build the bucket table.
set -u; cd ~/autoresearch/duckdb; source e108/common.sh; o=results/e108/case-count.txt
count() { # <columns> <rows> <match> <threads>
  echo "@ $1 $2 $3 threads=$4"
  bin/e108-count -readonly $database -c "SET threads=$4; SET unchained_join=true" -c ".output /dev/null" -c "$(query $1 $2 $3)" 2>&1 < /dev/null | grep -E "^E107|rror"
}
count_round() {
  cases | while read -r columns buckets rows match threads; do count $columns $rows $match $threads; done
  local build columns buckets rows threads repetition
  for build in $builds; do
    IFS=: read -r columns buckets rows <<< "$build"
    for threads in 1 16; do for repetition in 1 2 3 4 5; do count $columns $rows 10 $threads; done; done
  done
}
mkdir -p results/e108; locked count_round > $o
