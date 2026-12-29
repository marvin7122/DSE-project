#!/usr/bin/env bash
# E114: comparisons with AddressSanitizer, UndefinedBehaviorSanitizer and assertions, then with ThreadSanitizer (as
# e109/checks.sh), of the source in e114/v-new. The build lock is held for each of the two builds with its comparisons.
cd ~/autoresearch/duckdb; rm -f e114/DONE_checks; trap "touch ~/autoresearch/duckdb/e114/DONE_checks" EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
r=$PWD/e114/sanitizers; mkdir -p $r
rm -rf project/src project/duckdb_extension; cp -r e114/v-new/src e114/v-new/duckdb_extension project/
find project/src project/duckdb_extension -type f -exec touch {} +
./build_asan.sh; grep -E " error|rc " build_asan.log | cut -c1-200; grep -q "^rc 0 " build_asan.log || exit 1
cp build-check/duckdb bin/e114-check-$1
ASAN_OPTIONS=detect_leaks=0 project/duckdb_extension/test/compare_joins.sh $PWD/bin/e114-check-$1 $(mktemp -d /tmp/unchained-check-XXXX) > $r/asan.txt 2>&1
echo "address/undefined: $(grep failures $r/asan.txt), $(grep -c ^ok $r/asan.txt) ok, instrumented $(nm bin/e114-check-$1 | grep -c __asan_report)"; grep FAILED $r/asan.txt | head -30
[ "$2" = tsan ] || exit 0
sed 's/e109/e114/g; s/E109/E114/g' e109/tsan.sh > e114/tsan.sh
flock -u 9; sleep 5; flock 9
bash e114/tsan.sh
