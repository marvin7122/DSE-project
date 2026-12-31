#!/usr/bin/env bash
# E127: deliberate faults, each in a copy of the source, which the comparisons (or TSan) must catch.
source ~/autoresearch/duckdb/e127/functions.sh
r=$e/faults; mkdir -p $r
trap 'touch $e/DONE_faults' EXIT
for fault in null_check selection carry; do
  lock; copy_project fault; python3 -I $e/mutate.py $e/project-fault $fault; build_in fault $fault "${release[@]}"; unlock
  lock; compare $e/build-fault/duckdb project-fault $r/$fault.txt; unlock
  summary $fault $r/$fault.txt
done
rm -rf $e/build-fault $e/project-fault
runner=(setarch -R)
lock; copy_project tsan; python3 -I $e/mutate.py $e/project-tsan race; build_in tsan race "${tsan[@]}"; unlock
rm -f $r/race-report*
export TSAN_OPTIONS="suppressions=$d/src/.sanitizer-thread-suppressions.txt exitcode=66 log_path=$r/race-report"
lock; setarch -R $e/build-tsan/duckdb -csv -c "$(cat $e/dense.sql)" > $r/race.txt 2>&1; echo "race, dense query, 16 threads: exit $?"; unlock
echo "race reports (must be above 0): $(cat $r/race-report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
grep -h '^SUMMARY' $r/race-report* | sort | uniq -c | head -8 | cut -c1-220
tail -3 $r/race.txt
rm -rf $e/build-tsan $e/project-tsan
echo "faults done"
