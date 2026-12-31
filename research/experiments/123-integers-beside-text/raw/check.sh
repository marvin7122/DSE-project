#!/usr/bin/env bash
# E123: build the throwaway, compare its results with DuckDB's (the project's comparisons and the measured queries),
# and record which queries take the new path.
set -uo pipefail
cd ~/autoresearch/duckdb
source e123/functions.sh
build throw2 > e123/build-throw2.out 2>&1
cat e123/build-throw2.out
[ -x bin/e123-throw2 ] || exit 1
out=e123/check; mkdir -p $out
queries="2 5 7 9 10 16 18 21"
{ for name in dense_three_columns sparse_three_columns; do grep -P "^$name\t" e117/shapes.tsv; done
  for q in $queries; do
    printf 'q%02d\t%s\t%s\t\n' $q $tpch "$(bin/packed9 -readonly -noheader -list $tpch -c "SELECT query FROM tpch_queries() WHERE query_nr = $q" | tr '\n' ' ' | sed 's/; *$//')"
  done; } > e123/queries.tsv
(
  flock 9
  while IFS=$'\t' read -r name database sql setup; do
    for threads in 1 16; do
      for v in duckdb throw; do
        setting=true; [ $v = throw ] || setting=false
        bin/e123-throw2 -readonly -csv "$database" ${setup:+-c "$setup"} -c "SET threads = $threads" -c "SET unchained_join = $setting" \
          -c "SET unchained_aggregate = $setting" -c "${sql%;}" > $out/$name-$threads-$v.csv 2> $out/$name-$threads-$v.err
        echo "$v status $? $name $threads" >> $out/status.txt
      done
      if cmp -s $out/$name-$threads-duckdb.csv $out/$name-$threads-throw.csv && [ -s $out/$name-$threads-throw.csv ]; then r=equal; else r=DIFFERENT; fi
      echo "$name threads=$threads $r rows=$(($(wc -l < $out/$name-$threads-throw.csv) - 1)) new_path_joins=$(grep -c 'E123 new path' $out/$name-$threads-throw.err) $(grep -h 'E123 new path' $out/$name-$threads-throw.err | cut -d: -f2 | paste -sd';')"
    done
  done < e123/queries.tsv > $out/results.txt
  work=$(mktemp -d /tmp/e123-compare-XXXX)
  e123/v-throw/duckdb_extension/test/compare_joins.sh $PWD/bin/e123-throw2 $work > $out/compare.txt 2>&1
  echo "compare_joins exit $?" >> $out/results.txt
  rm -rf $work
) 9>> "$HOME/autoresearch/dse-build/build.lock"
cat $out/results.txt
grep -v " status 0 " $out/status.txt
echo "ok $(grep -c '^ok' $out/compare.txt), FAILED $(grep -c FAILED $out/compare.txt)"
tail -3 $out/compare.txt
