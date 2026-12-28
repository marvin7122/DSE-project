#!/usr/bin/env bash
# E113: the comparisons with DuckDB under AddressSanitizer, UndefinedBehaviorSanitizer and assertions, then under
# ThreadSanitizer with a control that it must report (as e109/checks.sh and e100/tsan.sh), of e113/v-final, in own
# directories. The build lock is held for each of the two parts.
cd ~/autoresearch/duckdb; e=$PWD/e113; r=$e/sanitizers; mkdir -p $r
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
rm -rf $e/project; mkdir -p $e/project; cp -r $e/v-final/src $e/v-final/duckdb_extension $e/project/
find $e/project -type f -exec touch {} +
configure=(cmake -S src -G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0)
compare=$e/project/duckdb_extension/test/compare_joins.sh

flock 9
"${configure[@]}" -B $e/build-check -DCMAKE_BUILD_TYPE=RelWithDebInfo -DFORCE_ASSERT=1 -DENABLE_SANITIZER=1 -DENABLE_UBSAN=1 -DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1 > $e/build-check.log 2>&1 && cmake --build $e/build-check -j 30 >> $e/build-check.log 2>&1 || { echo "BUILD FAILED check"; exit 1; }
cp $e/build-check/duckdb bin/e113-check
work=$(mktemp -d /tmp/e113-check-XXXX)
ASAN_OPTIONS=detect_leaks=0 $compare $PWD/bin/e113-check $work > $r/asan.txt 2>&1
echo "address/undefined: $(grep failures $r/asan.txt), $(grep -c ^ok $r/asan.txt) ok, instrumented $(nm bin/e113-check | grep -c __asan_report)"; grep FAILED $r/asan.txt | head
rm -rf $work; flock -u 9; sleep 5

flock 9
tsan=(-DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_THREAD_SANITIZER=1 -DENABLE_SANITIZER=0 -DENABLE_UBSAN=0 "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1 -g1" -DENABLE_JEMALLOC=OFF)
build_tsan() { # <name>
  setarch -R "${configure[@]}" -B $e/build-tsan "${tsan[@]}" > $e/build-$1.log 2>&1 && setarch -R cmake --build $e/build-tsan -j 30 >> $e/build-$1.log 2>&1 || { echo "BUILD FAILED $1"; exit 1; }
  cp $e/build-tsan/duckdb bin/e113-$1
}
build_tsan tsan; echo "instrumented symbols: $(nm bin/e113-tsan | grep -c __tsan_)"
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt print_suppressions=1 exitcode=66 second_deadlock_stack=1 log_path=$r/report"
work=$(mktemp -d /tmp/e113-tsan-XXXX)
setarch -R $compare $PWD/bin/e113-tsan $work > $r/tsan.txt 2>&1
rm -rf $work
echo "thread: $(grep -c ^ok $r/tsan.txt) ok, $(grep -c FAILED $r/tsan.txt) failed, reports $(cat $r/report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
f=$e/project/duckdb_extension/src/physical_unchained_join.cpp; cp $f $f.kept
sed -i 's/^  const std::scoped_lock lock{build_side.mutex};$//' $f; cmp -s $f $f.kept && echo 'CONTROL NOT CHANGED'
build_tsan tsan-without-lock; mv $f.kept $f
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt exitcode=66 log_path=$r/control"
setarch -R bin/e113-tsan-without-lock -c "SET threads=8; CREATE TABLE t AS SELECT i AS k FROM range(2000000) r(i); SELECT count(*) FROM t a JOIN t b ON a.k = b.k;" > $r/control-output.txt 2>&1
echo "control reports (must be above 0): $(cat $r/control* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
echo "checks done"
