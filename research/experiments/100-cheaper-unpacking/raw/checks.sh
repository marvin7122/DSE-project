#!/usr/bin/env bash
# E100: comparisons with a build with AddressSanitizer, UndefinedBehaviorSanitizer and assertions, then with ThreadSanitizer
# (as checks.sh and tsan_ext.sh, but with binaries of their own names and under the build lock). The source is `project/`.
cd ~/autoresearch/duckdb; rm -f e100/DONE_checks; trap "touch ~/autoresearch/duckdb/e100/DONE_checks" EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
r=$PWD/e100/sanitizers; mkdir -p $r
./build_asan.sh; grep -E " error|rc " build_asan.log | cut -c1-200; cp build-check/duckdb bin/e100-check
ASAN_OPTIONS=detect_leaks=0 project/duckdb_extension/test/compare_joins.sh $PWD/bin/e100-check $(mktemp -d /tmp/unchained-check-XXXX) > $r/asan.txt 2>&1
echo "address/undefined: $(grep failures $r/asan.txt), $(grep -c ^ok $r/asan.txt) ok, instrumented $(nm bin/e100-check | grep -c __asan_report)"; grep FAILED $r/asan.txt | head
sed -e "s/r=results\/tsan; mkdir -p \$r bin/r=e100\/sanitizers/" -e 's/build tsan;/build e100-tsan;/; s/bin\/tsan /bin\/e100-tsan /g; s/bin\/tsan)/bin\/e100-tsan)/; s/build tsan-without-lock/build e100-tsan-without-lock/; s/bin\/tsan-without-lock/bin\/e100-tsan-without-lock/; s/DONE_TSAN$/DONE_TSAN_E100/; s/DONE_TSAN;/DONE_TSAN_E100;/' tsan_ext.sh > e100/tsan.sh
grep -nE "bin/|build |r=" e100/tsan.sh
bash e100/tsan.sh
