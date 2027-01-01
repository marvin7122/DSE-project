#!/usr/bin/env bash
# E127: a dense aggregation on 16 threads under TSan, with the source (no report) and with the fault `race`, plain
# additions behind a mutex that no other thread knows (reports expected).
source ~/autoresearch/duckdb/e127/functions.sh
r=$e/faults; mkdir -p $r
trap 'touch $e/DONE_tsan16' EXIT
runner=(setarch -R)
for variant in source race; do
  lock; copy_project tsan
  [ $variant = source ] || python3 -I $e/mutate.py $e/project-tsan race
  build_in tsan tsan-$variant "${tsan[@]}"; unlock
  rm -f $r/$variant-report*
  export TSAN_OPTIONS="suppressions=$d/src/.sanitizer-thread-suppressions.txt exitcode=66 log_path=$r/$variant-report"
  lock; setarch -R $e/build-tsan/duckdb -csv -c "$(cat $e/dense.sql)" > $r/$variant.txt 2>&1; status=$?; unlock
  echo "$variant: exit $status, dense aggregate in plan $(grep -ci 'dense' $r/$variant.txt), reports $(cat $r/$variant-report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
  grep -h '^SUMMARY' $r/$variant-report* 2>/dev/null | sort | uniq -c | head -5 | cut -c1-200
  tail -2 $r/$variant.txt
done
rm -rf $e/build-tsan $e/project-tsan
echo "tsan16 done"
