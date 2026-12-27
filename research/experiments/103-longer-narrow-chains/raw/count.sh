#!/usr/bin/env bash
# E103: build the binaries, create the data and count, for every case, what the bucket table of the baseline
# (bin/e102-count, the instrumented current source) and of `narrow128` does.
set -eu; cd ~/autoresearch/duckdb; source e103/common.sh

builds() { for v in narrow128 control count-narrow128; do ./e103/build.sh $v; done; }

data() {
  local n wide
  for n in $sizes; do
    wide=""
    [ $n != 12500000 ] || wide=", (hash(i, 1) >> 24)::BIGINT AS w, (hash(i, 2) >> 24)::BIGINT AS w2, (hash(i, 3) >> 24)::BIGINT AS w3"
    # Unique random keys of 63 bits from another hash than E101 and E102. The small values take 16 bits each.
    bin/packed4 $database -c "CREATE TABLE b$n AS SELECT (hash(i, 103) >> 1)::BIGINT AS k, (hash(i, 11) >> 48)::BIGINT AS v,
      (hash(i, 12) >> 48)::BIGINT AS v2, (hash(i, 13) >> 48)::BIGINT AS v3$wide FROM (SELECT i::BIGINT AS i FROM range($n) r(i)) ORDER BY hash(i, 4)"
    # Column k matches in every row, column rare in one row of ten.
    bin/packed4 $database -c "CREATE TABLE p$n AS SELECT (hash(i % $n, 103) >> 1)::BIGINT AS k,
      (hash((hash(i, 6) % (10 * $n))::BIGINT, 103) >> 1)::BIGINT AS rare, i AS v FROM (SELECT i::BIGINT AS i FROM range(32000000) r(i)) ORDER BY hash(i, 5)"
  done
  for n in $sizes; do
    bin/packed4 -readonly -noheader -list $database -c "SELECT $n, count(*), count(DISTINCT k) FROM b$n" \
      -c "SELECT 'match', count(*) FILTER (k IN (SELECT k FROM b$n)), count(*) FILTER (rare IN (SELECT k FROM b$n)) FROM p$n"
  done > e103/data.txt
}

counts() {
  : > e103/count.txt
  cases | while read -r n columns match threads; do
    for binary in e102-count e103-count-narrow128; do
      echo "@ rows=$n columns=$columns match=$match threads=$threads build=$binary" >> e103/count.txt
      bin/$binary -readonly $database -c "SET threads=$threads; SET unchained_join=true; $settings" -c ".output /dev/null" -c "$(query $n $columns $match)" 2>&1 | grep -E "^E101|rror" >> e103/count.txt
    done
  done
}

locked builds
[ -e $database ] || locked data
locked counts
cat e103/data.txt
