#!/usr/bin/env bash
# E101: the clue of the benchmark as SQL. Build sides of the first rows of `build` with one and three value columns.
set -u; cd ~/autoresearch/duckdb; o=e101/count-clue.txt; : > $o
for rows in 720720 786000 1500000; do for threads in 1 16; do
  for shape in "b.v:one" "b.v), sum(b.v2), sum(b.v3:three"; do
    echo "@ rows=$rows columns=${shape##*:} threads=$threads" >> $o
    bin/e101-count -c "ATTACH 'db/shapes.duckdb' AS s (READ_ONLY)" -c "CREATE TEMP TABLE b AS SELECT * FROM s.build LIMIT $rows" -c "SET threads=$threads; SET unchained_join=true" -c ".output /dev/null" -c "SELECT sum(p.v), sum(${shape%:*}) FROM s.probe p JOIN b ON p.k = b.k" 2>&1 | grep -E "^E101|rror" >> $o
  done
done; done
cat $o
