#!/usr/bin/env bash
# E109: comparisons with AddressSanitizer, UndefinedBehaviorSanitizer and assertions, then with ThreadSanitizer (as
# e100/checks.sh), of the source in e109/v-runend. The build lock is held for each of the two builds with its comparisons.
cd ~/autoresearch/duckdb; rm -f e109/DONE_checks; trap "touch ~/autoresearch/duckdb/e109/DONE_checks" EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
r=$PWD/e109/sanitizers; mkdir -p $r
rm -rf project/src project/duckdb_extension; cp -r e109/v-runend/src e109/v-runend/duckdb_extension project/
find project/src project/duckdb_extension -type f -exec touch {} +
./build_asan.sh; grep -E " error|rc " build_asan.log | cut -c1-200; cp build-check/duckdb bin/e109-check
ASAN_OPTIONS=detect_leaks=0 project/duckdb_extension/test/compare_joins.sh $PWD/bin/e109-check $(mktemp -d /tmp/unchained-check-XXXX) > $r/asan.txt 2>&1
echo "address/undefined: $(grep failures $r/asan.txt), $(grep -c ^ok $r/asan.txt) ok, instrumented $(nm bin/e109-check | grep -c __asan_report)"; grep FAILED $r/asan.txt | head
sed 's/e100/e109/g; s/E100/E109/g' e100/tsan.sh > e109/tsan.sh
flock -u 9; sleep 5; flock 9
bash e109/tsan.sh
