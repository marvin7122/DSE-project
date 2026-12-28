#!/usr/bin/env bash
# E108: every binary must return the same result as DuckDB's own join for every case.
set -u; cd ~/autoresearch/duckdb; source e108/common.sh; o=results/${SERIES:-e108}/check.txt
check_round() {
  local wrong=0 checked=0
  while read -r columns buckets rows match threads; do
    expected=$(bin/packed4 -noheader -list -readonly $database -c "SET threads=16" -c "$(query $columns $rows $match)" 2>&1 < /dev/null)
    for v in ${CHECKED:-packed4 e108-control e108-overflow e108-filter e108-unchained}; do
      result=$(bin/$v -noheader -list -readonly $database -c "SET threads=$threads; SET unchained_join=true" -c "$(query $columns $rows $match)" 2>&1 < /dev/null)
      checked=$((checked + 1))
      [ "$result" = "$expected" ] || { wrong=$((wrong + 1)); echo "WRONG $v $columns $rows $match $threads: $result instead of $expected"; }
    done
  done < <(cases)
  echo "checked $checked, wrong $wrong"
}
mkdir -p results/${SERIES:-e108}; locked check_round | tee $o
