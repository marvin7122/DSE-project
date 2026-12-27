#!/usr/bin/env bash
# E107: create the data. Keys are unique and spread over a wide range, so that no dense table is used.
set -eu; cd ~/autoresearch/duckdb; source e107/common.sh; [ ! -e $database ] || { echo "error: $database exists"; exit 1; }
create_data() {
  { echo "CREATE MACRO spread(x) AS (hash(x + 1234567) >> 1)::BIGINT;"
    echo "CREATE MACRO low(x) AS (hash(x + 7654321) & 2147483647)::INTEGER;"
    echo "CREATE MACRO high(x) AS ((hash(x + 7654321) >> 32) & 2147483647)::INTEGER;"
    local values="i AS v, (hash(i + 1) >> 24)::BIGINT AS w, (hash(i + 2) >> 24)::BIGINT AS w2, (hash(i + 3) >> 24)::BIGINT AS w3"
    local n
    for n in $large 500000; do
      echo "CREATE TABLE a_b$n AS SELECT spread(i) AS k, $values FROM (SELECT i::BIGINT AS i FROM range($n) r(i)) ORDER BY hash(i + 4);"
    done
    for n in $keys2; do
      echo "CREATE TABLE k_b$n AS SELECT low(i) AS k1, high(i) AS k2, $values FROM (SELECT i::BIGINT AS i FROM range($n) r(i)) ORDER BY hash(i + 4);"
    done
    # A probe row matches if it picks a build row; else its number is behind all build rows.
    for n in $large 500000 $keys2; do
      local rows="SELECT i, CASE WHEN hash(i + 11) % 2 = 0 THEN (hash(i + 13) % $n)::BIGINT ELSE $n + i END AS h, CASE WHEN hash(i + 17) % 10 = 0 THEN (hash(i + 19) % $n)::BIGINT ELSE $n + i END AS t FROM (SELECT i::BIGINT AS i FROM range(32000000) r(i))"
      case " $keys2 " in
        *" $n "*) echo "CREATE TABLE k_p$n AS SELECT low(h) AS half1, high(h) AS half2, low(t) AS tenth1, high(t) AS tenth2, i AS v FROM ($rows) ORDER BY hash(i + 23);" ;;
        *) echo "CREATE TABLE a_p$n AS SELECT spread(h) AS half, spread(t) AS tenth, i AS v FROM ($rows) ORDER BY hash(i + 23);" ;;
      esac
    done
  } | bin/packed4 $database
  du -h $database
}
locked create_data
