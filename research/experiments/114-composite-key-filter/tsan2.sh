#!/usr/bin/env bash
# Build DuckDB and the extension with ThreadSanitizer and run the comparison queries, then repeat a query with a build
# whose lock in `Combine` is removed, which ThreadSanitizer must report.
set -u; cd ~/autoresearch/duckdb; rm -f DONE_TSAN_E114; r=e114/sanitizers
f=project/duckdb_extension/src/physical_unchained_join.cpp
# jemalloc is left out, because ThreadSanitizer does not see its allocations.
sed 's#build-release#build-tsan#g; s/CMAKE_BUILD_TYPE=Release/CMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_THREAD_SANITIZER=1 -DENABLE_SANITIZER=0 -DENABLE_UBSAN=0 -DCMAKE_CXX_FLAGS_RELWITHDEBINFO="-O1 -g1" -DENABLE_JEMALLOC=OFF/; s/DONE_EXT/DONE_TSAN_BUILD/g; s/build_ext.log/build_tsan.log/g' build_ext.sh > build_tsan.sh; chmod +x build_tsan.sh
build() { rm -f build-tsan/duckdb; setarch -R ./build_tsan.sh; cp build-tsan/duckdb bin/$1 || { echo "BUILD FAILED $1"; grep -E ' error|rc ' build_tsan.log | head; touch DONE_TSAN_E114; exit 1; }; }
build e114-tsan2; echo "instrumented symbols: $(nm bin/e114-tsan2 | grep -c __tsan_)"
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt print_suppressions=1 exitcode=66 second_deadlock_stack=1 log_path=$PWD/$r/report"
rm -f $r/report*; time setarch -R project/duckdb_extension/test/compare_joins.sh $PWD/bin/e114-tsan2 $(mktemp -d /tmp/unchained-tsan-XXXX) > $r/compare.txt 2>&1
grep -v '^ok' $r/compare.txt; grep -c '^ok' $r/compare.txt
echo "reports: $(cat $r/report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"; grep -h '^SUMMARY' $r/report* 2>/dev/null | sort | uniq -c | head -30
cp $f $f.kept; trap 'mv -f $f.kept $f' EXIT
sed -i 's/^  const std::scoped_lock lock{build_side.mutex};$//' $f; cmp -s $f $f.kept && echo 'CONTROL NOT CHANGED'
build e114-tsan2-without-lock
export TSAN_OPTIONS="suppressions=$PWD/src/.sanitizer-thread-suppressions.txt exitcode=66 log_path=$PWD/$r/control"; rm -f $r/control*
setarch -R bin/e114-tsan2-without-lock -c "SET threads=8; CREATE TABLE t AS SELECT i AS k FROM range(2000000) r(i); SELECT count(*) FROM t a JOIN t b ON a.k = b.k;" > $r/control-output.txt 2>&1
echo "control reports (must be above 0): $(cat $r/control* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
touch DONE_TSAN_E114
