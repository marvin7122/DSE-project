#!/usr/bin/env bash
# E129: the checks of the two rule variants before their timing: compare_joins.sh, equal results of the timed queries
# with 1 and 16 threads, and in which of them a dictionary is built.
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e129; r=$e/checks; cd $e
trap 'touch $e/DONE_check_r' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
for v in r1 r2; do
  flock 9
  work=$(mktemp -d /tmp/e129-compare-XXXX)
  timeout -k 10 1800 $e/v-a/duckdb_extension/test/compare_joins.sh $d/bin/e129-$v $work > $r/compare-$v.txt 2>&1 9>&-
  echo "e129-$v compare_joins exit $? ok $(grep -c ^ok $r/compare-$v.txt) failed $(grep -c FAILED $r/compare-$v.txt)"
  rm -rf $work; flock -u 9; sleep 5
done
flock 9
: > $r/results-r.csv
for threads in 1 16; do
  for name in $(cat rule-queries.txt); do
    IFS=$'\t' read -r _ database sql setup < <(awk -F'\t' -v name=$name '$1 == name' all.tsv)
    for v in packed11 e129-r1 e129-r2; do
      DSE_E129_TRACE=1 timeout -k 10 900 $d/bin/$v -readonly -csv "$database" ${setup:+-c "$setup"} -c "SET threads = $threads" \
        -c "SET unchained_join = true" -c "SET unchained_aggregate = true" -c "${sql%;}" 2> $r/out/r.err 9>&- | LC_ALL=C sort > $r/out/r-$v.csv
      [ $v = packed11 ] && continue
      if cmp -s $r/out/r-packed11.csv $r/out/r-$v.csv; then s=equal; else s=DIFFERENT; fi
      echo "$name,$threads,$v,$s,$(grep -c 'E129 dict' $r/out/r.err)" >> $r/results-r.csv
    done
  done
done
echo "equal $(grep -c ,equal, $r/results-r.csv), different $(grep -c DIFFERENT $r/results-r.csv)"
grep DIFFERENT $r/results-r.csv
echo "check done"
