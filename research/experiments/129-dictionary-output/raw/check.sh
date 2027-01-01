#!/usr/bin/env bash
# E129: before the timing. compare_joins.sh with both throwaways, extra queries on the dictionary cases, and equal
# results of every TPC-DS and TPC-H query and shape as packed11 with 1 and 16 threads, with a count of the dictionaries.
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e129; r=$e/checks; mkdir -p $r/out
trap 'touch $e/DONE_check' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
for v in a b; do
  flock 9
  work=$(mktemp -d /tmp/e129-compare-XXXX)
  timeout -k 10 1800 $e/v-a/duckdb_extension/test/compare_joins.sh $d/bin/e129-$v $work > $r/compare-$v.txt 2>&1 9>&-
  echo "e129-$v compare_joins exit $? ok $(grep -c ^ok $r/compare-$v.txt) failed $(grep -c FAILED $r/compare-$v.txt)"
  grep -h 'failures' $r/compare-$v.txt
  rm -rf $work; flock -u 9; sleep 5
done

# NULL and empty texts, repeated build keys, filters above the join, few matches per chunk (cached output) and output
# that outlives its chunk, with builds below and above the chunk size and the limit of the aggregation.
flock 9
rm -f $r/extra.duckdb
$d/bin/packed11 $r/extra.duckdb > /dev/null 9>&- <<'SQL'
CREATE TABLE build AS SELECT i AS k, CASE WHEN i % 7 = 0 THEN NULL WHEN i % 5 = 0 THEN '' WHEN i % 3 = 0 THEN 'x' || (i % 11)
  ELSE 'a much longer text, not inlined, number ' || i END AS t, CASE WHEN i % 13 = 0 THEN NULL ELSE i % 100 END AS n,
  (i % 17)::DECIMAL(15,2) AS m FROM range(0, 60000) r(i);
CREATE TABLE small AS SELECT * FROM build WHERE k < 40;
CREATE TABLE twice AS SELECT * FROM small UNION ALL SELECT k, t || '!', n, m FROM small;
CREATE TABLE probe AS SELECT (i * 7919) % 90000 AS k, i % 1000 AS v FROM range(0, 500000) r(i);
SQL
: > $r/extra.txt
for build in build small twice; do
  n=0
  for query in \
    "SELECT t, n, m, count(*), sum(v) FROM probe JOIN $build b USING (k) GROUP BY ALL" \
    "SELECT t, count(*), sum(v) FROM probe JOIN $build b USING (k) GROUP BY t" \
    "SELECT upper(t), length(t), count(*) FROM probe JOIN $build b USING (k) GROUP BY ALL" \
    "SELECT v, t, n, m FROM probe JOIN $build b USING (k) WHERE v < 20 AND (t LIKE '%1%' OR t = '' OR t IS NULL)" \
    "SELECT v, t, n, m, probe.k FROM probe JOIN $build b USING (k) WHERE v = 3" \
    "SELECT CASE WHEN t = 'x1' THEN 1 ELSE 0 END c, t || '?' u, n + 1, count(*) FROM probe JOIN $build b USING (k) GROUP BY ALL" \
    "SELECT t, v FROM probe JOIN $build b USING (k) ORDER BY t, v LIMIT 5000" \
    "SELECT b.t, c.t, count(*) FROM probe JOIN $build b USING (k) JOIN small c ON c.k = b.n GROUP BY ALL" \
    "SELECT t, count(*) FROM probe JOIN (SELECT * FROM $build WHERE k < 0) b USING (k) GROUP BY t"; do
    n=$((n + 1))
    for threads in 1 16; do
      for v in packed11 e129-a e129-b; do
        DSE_E129_TRACE=1 $d/bin/$v -readonly -csv $r/extra.duckdb -c "SET threads = $threads" -c "$query" 2> $r/out/x.err 9>&- | LC_ALL=C sort > $r/out/x-$v.csv
        [ $v = packed11 ] && continue
        if cmp -s $r/out/x-packed11.csv $r/out/x-$v.csv; then s=equal; else s=DIFFERENT; fi
        echo "$s $v $build query$n threads=$threads rows=$(wc -l < $r/out/x-$v.csv) dictionaries=$(grep -c 'E129 dict' $r/out/x.err) errors=$(grep -ci error $r/out/x.err)" >> $r/extra.txt
      done
    done
  done
done
echo "extra: $(grep -c ^equal $r/extra.txt) equal, $(grep -c ^DIFFERENT $r/extra.txt) different"
flock -u 9; sleep 5

for threads in 1 16; do
  flock 9
  while IFS=$'\t' read -r name database sql setup; do
    for v in packed11 e129-a e129-b; do
      DSE_E129_TRACE=1 timeout -k 10 900 $d/bin/$v -readonly -csv "$database" ${setup:+-c "$setup"} -c "SET threads = $threads" \
        -c "SET unchained_join = true" -c "SET unchained_aggregate = true" -c "${sql%;}" 2> $r/out/$name-$threads-$v.err 9>&- \
        > $r/out/$name-$threads-$v.raw
      status=$?
      LC_ALL=C sort $r/out/$name-$threads-$v.raw > $r/out/$name-$threads-$v.csv
      [ $v = packed11 ] && continue
      if [ $status = 0 ] && cmp -s $r/out/$name-$threads-packed11.csv $r/out/$name-$threads-$v.csv; then s=equal; else s=DIFFERENT; fi
      echo "$name,$threads,$v,$s,$status,$(grep -c 'E129 dict' $r/out/$name-$threads-$v.err)"
    done
    rm -f $r/out/$name-$threads-*.raw
  done < $e/all.tsv > $r/results-$threads.csv
  echo "threads $threads: $(grep -c ,equal, $r/results-$threads.csv) equal, $(grep -c DIFFERENT $r/results-$threads.csv) different"
  grep DIFFERENT $r/results-$threads.csv
  flock -u 9; sleep 5
done
echo "check done"
