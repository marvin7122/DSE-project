#!/usr/bin/env bash
# E102: create the data once and count, for every case, what the bucket table of each instrumented build does.
# The caller holds the lock.
set -eu; cd ~/autoresearch/duckdb; source e102/cases.sh
if [ ! -e $database ]; then
  for n in $sizes; do
    # Unique random keys of 63 bits. The values take 40 bits each, so that three of them are never packed into one word.
    bin/packed4 $database -c "CREATE TABLE b$n AS SELECT (hash(i) >> 1)::BIGINT AS k, (hash(i + 1) >> 24)::BIGINT AS v,
      (hash(i + 2) >> 24)::BIGINT AS v2, (hash(i + 3) >> 24)::BIGINT AS v3 FROM (SELECT i::BIGINT AS i FROM range($n) r(i)) ORDER BY hash(i + 4)"
    # Column k matches in every row, column rare in one row of ten.
    bin/packed4 $database -c "CREATE TABLE p$n AS SELECT (hash(i % $n) >> 1)::BIGINT AS k,
      (hash((hash(i + 6) % (10 * $n))::BIGINT) >> 1)::BIGINT AS rare, i AS v FROM (SELECT i::BIGINT AS i FROM range(32000000) r(i)) ORDER BY hash(i + 5)"
  done
  for n in $sizes; do
    bin/packed4 -readonly -noheader -list $database -c "SELECT $n, count(*), count(DISTINCT k) FROM b$n" \
      -c "SELECT 'match', count(*) FILTER (k IN (SELECT k FROM b$n)), count(*) FILTER (rare IN (SELECT k FROM b$n)) FROM p$n"
  done > e102/data.txt
fi
o=e102/count.txt; : > $o
for n in $sizes; do for columns in one three; do for match in all tenth; do for threads in 1 16; do
  for build in count count-fill50 count-chain128; do
    echo "@ rows=$n columns=$columns match=$match threads=$threads build=$build" >> $o
    bin/e102-$build -readonly $database -c "SET threads=$threads; SET unchained_join=true" -c ".output /dev/null" -c "$(query $n $columns $match)" 2>&1 | grep -E "^E101|rror" >> $o
  done
done; done; done; done
echo "counted $(grep -c '^@' $o) runs $(date +%T)"; cat e102/data.txt
