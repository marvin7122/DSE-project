#!/usr/bin/env bash
# E108: create the data. Keys are two 31-bit columns from a hash with an offset that no earlier experiment used.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh; [ ! -e $database ] || { echo "error: $database exists"; exit 1; }
create_data() {
  { echo "CREATE MACRO low(x) AS (hash(x + 31415926) & 2147483647)::INTEGER;"
    echo "CREATE MACRO high(x) AS ((hash(x + 31415926) >> 32) & 2147483647)::INTEGER;"
    local build columns buckets n m keys picks
    for build in $builds; do
      IFS=: read -r columns buckets n <<< "$build"
      echo "CREATE TABLE b$n AS SELECT low(i) AS k1, high(i) AS k2, i AS v, (hash(i + 1) >> 24)::BIGINT AS w, (hash(i + 2) >> 24)::BIGINT AS w2, (hash(i + 3) >> 24)::BIGINT AS w3 FROM (SELECT i::BIGINT AS i FROM range($n) r(i)) ORDER BY hash(i + 4);"
      # A probe row matches if it picks a build row; else its number is behind all build rows.
      picks=""; keys=""
      for m in $matches; do
        picks="$picks, CASE WHEN hash(i + 100 + $m) % 100 < $m THEN (hash(i + 200 + $m) % $n)::BIGINT ELSE $n + i END AS n$m"
        keys="$keys low(n$m) AS m${m}a, high(n$m) AS m${m}b,"
      done
      echo "CREATE TABLE p$n AS SELECT $keys i AS v FROM (SELECT i$picks FROM (SELECT i::BIGINT AS i FROM range(32000000) r(i))) ORDER BY hash(i + 5);"
    done
  } | bin/packed4 $database
  du -h $database
}
locked create_data
