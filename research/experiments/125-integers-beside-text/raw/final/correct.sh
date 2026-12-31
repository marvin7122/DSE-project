#!/usr/bin/env bash
# E125, stage 1 on the frozen source (e125/frozen): the three code layouts bin/e125-r1 to r3 (padding of E104 and E115,
# r1 is the plain build), compare_joins.sh with them, under ASan with UBSan, and under TSan with a control that it must
# report. One hold of the build lock per build and its run. Prints "STOP: ..." and ends at the first failure.
cd ~/autoresearch/duckdb
source e115/functions.sh # options, copy_project, pad
e=$PWD/e125
r=$e/final/checks; mkdir -p $r
exec 9>> "$HOME/autoresearch/dse-build/build.lock"

compare() { # <shell> <project> <output>
  local work
  work=$(mktemp -d /tmp/e125-final-XXXX)
  $e/$2/duckdb_extension/test/compare_joins.sh $1 $work > $3 2>&1
  rm -rf $work
}

for layout in 1 2 3; do
  [ ! -e bin/e125-r$layout ] || { echo "STOP: bin/e125-r$layout exists"; exit 1; }
  flock 9
  copy_project release $e/frozen
  [ $layout = 1 ] || pad release $layout
  cmake -S src -B $e/build-release "${options[@]}" -DCMAKE_BUILD_TYPE=Release \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project-release/duckdb_extension/extension_config.cmake > $e/build-r$layout.log 2>&1 &&
    cmake --build $e/build-release -j 30 >> $e/build-r$layout.log 2>&1 || { echo "STOP: BUILD FAILED r$layout"; exit 1; }
  cp -n $e/build-release/duckdb bin/e125-r$layout
  echo "built e125-r$layout $(sha256sum bin/e125-r$layout | cut -c1-16) $(date +%T)"
  compare $PWD/bin/e125-r$layout project-release $r/release-r$layout.txt
  flock -u 9; sleep 5
  echo "release r$layout: $(grep failures $r/release-r$layout.txt), $(grep -c ^ok $r/release-r$layout.txt) ok"
  grep -q "^0 failures" $r/release-r$layout.txt || { echo "STOP: release comparisons failed"; exit 1; }
done

configure=(cmake -S src "${options[@]}")
flock 9
copy_project check $e/frozen
"${configure[@]}" -B $e/build-check -DDUCKDB_EXTENSION_CONFIGS=$e/project-check/duckdb_extension/extension_config.cmake \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DFORCE_ASSERT=1 -DENABLE_SANITIZER=1 -DENABLE_UBSAN=1 \
  -DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1 > $e/build-check.log 2>&1 &&
  cmake --build $e/build-check -j 30 >> $e/build-check.log 2>&1 || { echo "STOP: BUILD FAILED check"; exit 1; }
ASAN_OPTIONS=detect_leaks=0 compare $e/build-check/duckdb project-check $r/asan.txt
echo "address/undefined: $(grep failures $r/asan.txt), $(grep -c ^ok $r/asan.txt) ok, instrumented $(nm $e/build-check/duckdb | grep -c __asan_report), reports $(grep -cE 'runtime error:|AddressSanitizer' $r/asan.txt)"
rm -rf $e/build-check $e/project-check; flock -u 9; sleep 5
grep -q "^0 failures" $r/asan.txt || { echo "STOP: ASan comparisons failed"; exit 1; }

flock 9
copy_project tsan $e/frozen
tsan=(-DDUCKDB_EXTENSION_CONFIGS=$e/project-tsan/duckdb_extension/extension_config.cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo
  -DENABLE_THREAD_SANITIZER=1 -DENABLE_SANITIZER=0 -DENABLE_UBSAN=0 "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1 -g1"
  -DENABLE_JEMALLOC=OFF)
build_tsan() { # <name>
  setarch -R "${configure[@]}" -B $e/build-tsan "${tsan[@]}" > $e/build-$1.log 2>&1 &&
    setarch -R cmake --build $e/build-tsan -j 30 >> $e/build-$1.log 2>&1 || { echo "STOP: BUILD FAILED $1"; exit 1; }
}
build_tsan tsan
echo "instrumented symbols: $(nm $e/build-tsan/duckdb | grep -c __tsan_)"
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt print_suppressions=1 exitcode=66 second_deadlock_stack=1 log_path=$r/report"
work=$(mktemp -d /tmp/e125-tsan-XXXX)
setarch -R $e/project-tsan/duckdb_extension/test/compare_joins.sh $e/build-tsan/duckdb $work > $r/tsan.txt 2>&1
rm -rf $work
echo "thread: $(grep failures $r/tsan.txt), $(grep -c ^ok $r/tsan.txt) ok, reports $(cat $r/report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
f=$e/project-tsan/duckdb_extension/src/physical_unchained_join.cpp
cp $f $f.kept
sed -i 's/^  const std::scoped_lock lock{build_side.mutex};$//' $f
cmp -s $f $f.kept && echo 'CONTROL NOT CHANGED'
build_tsan tsan-without-lock
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt exitcode=66 log_path=$r/control"
setarch -R $e/build-tsan/duckdb -c "SET threads=8; CREATE TABLE t AS SELECT i AS k FROM range(2000000) r(i); SELECT count(*) FROM t a JOIN t b ON a.k = b.k;" > $r/control-output.txt 2>&1
echo "control reports (must be above 0): $(cat $r/control* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
rm -rf $e/build-tsan $e/project-tsan
flock -u 9
grep -q "^0 failures" $r/tsan.txt && ! ls $r/report* > /dev/null 2>&1 || { echo "STOP: TSan failed or reported"; exit 1; }
echo "checks done"
