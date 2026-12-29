#!/usr/bin/env bash
# E115: the comparisons with DuckDB under AddressSanitizer, UndefinedBehaviorSanitizer and assertions, then under
# ThreadSanitizer with a control that it must report, of e115/v-final, each from a source copy of its own. The build
# lock is held for each of the two parts. The builds are removed at the end of each part, because the disk is full.
cd ~/autoresearch/duckdb; source e115/functions.sh; r=$e/sanitizers; mkdir -p $r
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
configure=(cmake -S src "${options[@]}")

flock 9
copy_project check $e/v-final
"${configure[@]}" -B $e/build-check -DDUCKDB_EXTENSION_CONFIGS=$e/project-check/duckdb_extension/extension_config.cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo -DFORCE_ASSERT=1 -DENABLE_SANITIZER=1 -DENABLE_UBSAN=1 -DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1 > $e/build-check.log 2>&1 && cmake --build $e/build-check -j 30 >> $e/build-check.log 2>&1 || { echo "BUILD FAILED check"; exit 1; }
work=$(mktemp -d /tmp/e115-check-XXXX)
ASAN_OPTIONS=detect_leaks=0 $e/project-check/duckdb_extension/test/compare_joins.sh $e/build-check/duckdb $work > $r/asan.txt 2>&1
echo "address/undefined: $(grep failures $r/asan.txt), $(grep -c ^ok $r/asan.txt) ok, instrumented $(nm $e/build-check/duckdb | grep -c __asan_report)"; grep FAILED $r/asan.txt | head
rm -rf $work $e/build-check; flock -u 9; sleep 5

flock 9
copy_project tsan $e/v-final
tsan=(-DDUCKDB_EXTENSION_CONFIGS=$e/project-tsan/duckdb_extension/extension_config.cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_THREAD_SANITIZER=1 -DENABLE_SANITIZER=0 -DENABLE_UBSAN=0 "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1 -g1" -DENABLE_JEMALLOC=OFF)
build_tsan() { # <name>
  setarch -R "${configure[@]}" -B $e/build-tsan "${tsan[@]}" > $e/build-$1.log 2>&1 && setarch -R cmake --build $e/build-tsan -j 30 >> $e/build-$1.log 2>&1 || { echo "BUILD FAILED $1"; exit 1; }
}
build_tsan tsan; echo "instrumented symbols: $(nm $e/build-tsan/duckdb | grep -c __tsan_)"
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt print_suppressions=1 exitcode=66 second_deadlock_stack=1 log_path=$r/report"
work=$(mktemp -d /tmp/e115-tsan-XXXX)
setarch -R $e/project-tsan/duckdb_extension/test/compare_joins.sh $e/build-tsan/duckdb $work > $r/tsan.txt 2>&1
rm -rf $work
echo "thread: $(grep -c ^ok $r/tsan.txt) ok, $(grep -c FAILED $r/tsan.txt) failed, reports $(cat $r/report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
f=$e/project-tsan/duckdb_extension/src/physical_unchained_join.cpp; cp $f $f.kept
sed -i 's/^  const std::scoped_lock lock{build_side.mutex};$//' $f; cmp -s $f $f.kept && echo 'CONTROL NOT CHANGED'
build_tsan tsan-without-lock
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt exitcode=66 log_path=$r/control"
setarch -R $e/build-tsan/duckdb -c "SET threads=8; CREATE TABLE t AS SELECT i AS k FROM range(2000000) r(i); SELECT count(*) FROM t a JOIN t b ON a.k = b.k;" > $r/control-output.txt 2>&1
echo "control reports (must be above 0): $(cat $r/control* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
rm -rf $e/build-tsan
echo "checks done"
