#!/usr/bin/env bash
# E125: the smallest build side for which integers beside the row number pay. Build tables of n rows with two integers
# and a short text, probes of 16 million rows with random keys, and a query that reads two or one of the integers.
# Usage: micro.sh <baseline shell> <candidate shell without the criterion> <output directory>
set -euo pipefail
cd ~/autoresearch/duckdb
baseline=$1; candidate=$2; out=$3
database=$PWD/e125/micro.duckdb
sizes="1000 10000 30000 100000 300000 1000000 3000000 8000000"
if [ ! -e $database ]; then
  ( flock 9
    for n in $sizes; do
      echo "CREATE TABLE build_$n AS SELECT i AS k, (i % 1000)::INTEGER AS a, (i % 77)::INTEGER AS b, 'Brand#' || (i % 55) AS s FROM range($n) r(i) ORDER BY hash(i);"
      echo "CREATE TABLE probe_$n AS SELECT (hash(i) % $n)::BIGINT AS k FROM range(16000000) r(i);"
    done | bin/$baseline $database
  ) 9>> "$HOME/autoresearch/dse-build/build.lock"
fi
for n in $sizes; do
  printf 'two_integers_%s\t%s\tSELECT sum(b.a), sum(b.b), sum(length(b.s)) FROM probe_%s p JOIN build_%s b ON p.k = b.k\t\n' $n $database $n $n
  printf 'one_integer_%s\t%s\tSELECT sum(b.a), sum(length(b.s)) FROM probe_%s p JOIN build_%s b ON p.k = b.k\t\n' $n $database $n $n
done > e125/micro.tsv
for n in 1000 8000000; do
  echo "joins on the new path with $n build rows: $(bin/$candidate -readonly -noheader -list $database -c "SET unchained_join = true" -c "EXPLAIN (FORMAT json) SELECT sum(b.a), sum(length(b.s)) FROM probe_$n p JOIN build_$n b ON p.k = b.k" | grep -c 'Beside Row Number')"
done
bash e125/bound.sh $out e125/micro.tsv 5 $baseline $candidate
python3 -I e125/evaluate.py $out $baseline $candidate > $out/result.txt
cat $out/result.txt
