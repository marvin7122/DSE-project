#!/usr/bin/env bash
# E119, on the server in ~/autoresearch/duckdb, each part from a source copy of its own and under the build lock: a
# mutant whose filtered search finds nothing, which the comparisons must report; the comparisons with DuckDB under
# AddressSanitizer, UndefinedBehaviorSanitizer and assertions; then under ThreadSanitizer with a control that it must
# report. The builds are removed at the end of each part, because the disk is full.
cd ~/autoresearch/duckdb
source e115/functions.sh
e=$PWD/e119
r=$e/sanitizers
mkdir -p $r
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
runner=() # ThreadSanitizer's build and runs need a fixed address layout: `setarch -R`.

build_in() { # <purpose> <cmake option>...
  local purpose=$1; shift
  "${runner[@]}" cmake -S src "${options[@]}" -B $e/build-$purpose \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project-$purpose/duckdb_extension/extension_config.cmake "$@" > $e/build-$purpose.log 2>&1 &&
    "${runner[@]}" cmake --build $e/build-$purpose -j 30 >> $e/build-$purpose.log 2>&1 || { echo "BUILD FAILED $purpose"; exit 1; }
}
compare() { # <purpose> <output>
  local work
  work=$(mktemp -d /tmp/e119-$1-XXXX)
  $e/project-$1/duckdb_extension/test/compare_joins.sh $e/build-$1/duckdb $work > $2 2>&1
  rm -rf $work
}

flock 9
copy_project mutant $e/v-cand
f=$e/project-mutant/src/bucket_table.h
sed -i 's/static_cast<std::size_t>(filters_.could_contain(first_buckets\[step_index\], tags\[step_index\]));/0;/' $f
! grep -q "filters_.could_contain" $f || { echo "MUTANT NOT CHANGED"; exit 1; }
build_in mutant -DCMAKE_BUILD_TYPE=Release
compare mutant $r/mutant.txt
echo "mutant, failures must be above 0: $(grep -c FAILED $r/mutant.txt)"
rm -rf $e/build-mutant; flock -u 9; sleep 5

flock 9
copy_project check $e/v-cand
build_in check -DCMAKE_BUILD_TYPE=RelWithDebInfo -DFORCE_ASSERT=1 -DENABLE_SANITIZER=1 -DENABLE_UBSAN=1 -DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1
export ASAN_OPTIONS=detect_leaks=0
compare check $r/asan.txt
echo "address/undefined: $(grep failures $r/asan.txt), $(grep -c ^ok $r/asan.txt) ok, instrumented $(nm $e/build-check/duckdb | grep -c __asan_report)"
grep FAILED $r/asan.txt | head
unset ASAN_OPTIONS
rm -rf $e/build-check; flock -u 9; sleep 5

flock 9
copy_project tsan $e/v-cand
tsan=(-DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_THREAD_SANITIZER=1 -DENABLE_SANITIZER=0 -DENABLE_UBSAN=0 "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1 -g1" -DENABLE_JEMALLOC=OFF)
runner=(setarch -R)
build_in tsan "${tsan[@]}"
echo "instrumented symbols: $(nm $e/build-tsan/duckdb | grep -c __tsan_)"
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt print_suppressions=1 exitcode=66 second_deadlock_stack=1 log_path=$r/report"
work=$(mktemp -d /tmp/e119-tsan-XXXX)
setarch -R $e/project-tsan/duckdb_extension/test/compare_joins.sh $e/build-tsan/duckdb $work > $r/tsan.txt 2>&1
rm -rf $work
echo "thread: $(grep -c ^ok $r/tsan.txt) ok, $(grep -c FAILED $r/tsan.txt) failed, reports $(cat $r/report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
f=$e/project-tsan/duckdb_extension/src/physical_unchained_join.cpp
cp $f $f.kept
sed -i 's/^  const std::scoped_lock lock{build_side.mutex};$//' $f
cmp -s $f $f.kept && echo 'CONTROL NOT CHANGED'
build_in tsan "${tsan[@]}"
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt exitcode=66 log_path=$r/control"
setarch -R $e/build-tsan/duckdb -c "SET threads=8; CREATE TABLE t AS SELECT i AS k FROM range(2000000) r(i); SELECT count(*) FROM t a JOIN t b ON a.k = b.k;" > $r/control-output.txt 2>&1
echo "control reports (must be above 0): $(cat $r/control* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
rm -rf $e/build-tsan
echo "checks done"
