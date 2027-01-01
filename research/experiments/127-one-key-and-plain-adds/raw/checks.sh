#!/usr/bin/env bash
# E127: compare_joins.sh with a Release build (bin/e127-s1), under ASan with UBSan, and under TSan with a query on 16
# threads. One hold of the build lock per build and per run.
source ~/autoresearch/duckdb/e127/functions.sh
r=$e/checks; mkdir -p $r
trap 'touch $e/DONE_checks' EXIT
for step in ${@:-release asan tsan}; do
  case $step in
    release)
      [ ! -e $d/bin/e127-s1 ] || { echo "STOP: bin/e127-s1 exists"; exit 1; }
      lock; copy_project release; build_in release release "${release[@]}"; cp -n $e/build-release/duckdb $d/bin/e127-s1; unlock
      echo "built e127-s1 $(sha256sum $d/bin/e127-s1 | cut -c1-16)"
      lock; compare $d/bin/e127-s1 project-release $r/release.txt; unlock
      summary release $r/release.txt ;;
    asan)
      lock; copy_project asan; build_in asan asan "${asan[@]}"; unlock
      lock; ASAN_OPTIONS=detect_leaks=0 compare $e/build-asan/duckdb project-asan $r/asan.txt; unlock
      echo "instrumented $(nm $e/build-asan/duckdb | grep -c __asan_report)"
      summary address/undefined $r/asan.txt
      rm -rf $e/build-asan ;;
    tsan)
      runner=(setarch -R)
      lock; copy_project tsan; build_in tsan tsan "${tsan[@]}"; unlock
      echo "instrumented symbols: $(nm $e/build-tsan/duckdb | grep -c __tsan_)"
      rm -f $r/report*
      export TSAN_OPTIONS="suppressions=$d/src/.sanitizer-thread-suppressions.txt print_suppressions=1 exitcode=66 second_deadlock_stack=1 log_path=$r/report"
      lock; compare $e/build-tsan/duckdb project-tsan $r/tsan.txt; unlock
      summary thread $r/tsan.txt
      lock; setarch -R $e/build-tsan/duckdb -csv -c "$(cat $e/dense.sql)" > $r/dense16.txt 2>&1; echo "dense query, 16 threads: exit $?"; unlock
      echo "reports: $(cat $r/report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
      unset TSAN_OPTIONS; runner=() ;;
  esac
done
echo "checks done"
