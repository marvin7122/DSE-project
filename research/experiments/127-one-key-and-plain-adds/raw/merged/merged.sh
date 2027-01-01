#!/usr/bin/env bash
# E127 together with E125: build of the merged source as bin/packed11 and packed11-control, compare_joins.sh in Release,
# with ASan and UBSan and with TSan, a dense aggregation on 16 threads under TSan, the daily gate, and the short timing
# check against packed10. One hold of the build lock per build and per run; no child keeps its descriptor.
source ~/autoresearch/duckdb/e127/functions.sh
cd $d
e127=$e
e=$e127/merged
r=$e/checks; mkdir -p $r
trap 'touch $e/DONE_merged' EXIT

project() { # <purpose>
  rm -rf $e/project-$1; mkdir -p $e/project-$1; cp -r $e/source/src $e/source/duckdb_extension $e/project-$1/
  find $e/project-$1 -type f -exec touch {} +
}
limited_build() { # <purpose> <runner or env> <cmake option>...
  local purpose=$1 runner=$2; shift 2
  timeout -k 30 3600 $runner cmake -S $d/src "${options[@]}" -B $e/build-$purpose \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project-$purpose/duckdb_extension/extension_config.cmake "$@" > $e/build-$purpose.log 2>&1 9>&- &&
    timeout -k 30 3600 $runner cmake --build $e/build-$purpose -j 30 >> $e/build-$purpose.log 2>&1 9>&- ||
    { echo "STOP: BUILD FAILED $purpose"; exit 1; }
}
limited_compare() { # <time limit> <runner> <shell> <project> <output>
  local work
  work=$(mktemp -d /tmp/e127-merged-XXXX)
  JOBS=8 timeout -k 30 $1 $2 $e/$4/duckdb_extension/test/compare_joins.sh $3 $work > $5 2>&1 9>&- || true
  rm -rf $work
}

for name in packed11 packed11-control; do [ ! -e bin/$name ] || { echo "STOP: bin/$name exists"; exit 1; }; done
lock; project release; limited_build release env -DCMAKE_BUILD_TYPE=Release
cp $e/build-release/duckdb bin/packed11; cp bin/packed11 bin/packed11-control; unlock
sha256sum bin/packed11 bin/packed11-control | sed "s|$HOME|~|" | tee $r/binaries.txt
lock; limited_compare 1800 env $d/bin/packed11 project-release $r/release.txt; unlock
summary release $r/release.txt
grep -q "^0 failures" $r/release.txt || { echo "STOP: release comparisons failed"; exit 1; }
touch $e/DONE_packed11

lock; project asan; limited_build asan env "${asan[@]}"; unlock
lock; ASAN_OPTIONS=detect_leaks=0 limited_compare 2400 env $e/build-asan/duckdb project-asan $r/asan.txt; unlock
echo "instrumented $(nm $e/build-asan/duckdb | grep -c __asan_report)"
summary address/undefined $r/asan.txt
rm -rf $e/build-asan $e/project-asan
grep -q "^0 failures" $r/asan.txt || { echo "STOP: ASan comparisons failed"; exit 1; }

lock; project tsan; limited_build tsan "setarch -R" "${tsan[@]}"; unlock
echo "instrumented symbols: $(nm $e/build-tsan/duckdb | grep -c __tsan_)"
rm -f $r/report*
export TSAN_OPTIONS="suppressions=$d/src/.sanitizer-thread-suppressions.txt print_suppressions=1 exitcode=66 second_deadlock_stack=1 log_path=$r/report"
lock; limited_compare 2400 "setarch -R" $e/build-tsan/duckdb project-tsan $r/tsan.txt; unlock
summary thread $r/tsan.txt
lock; timeout -k 30 600 setarch -R $e/build-tsan/duckdb -csv -c "$(cat $e127/dense.sql)" > $r/dense16.txt 2>&1 9>&-; status=$?; unlock
echo "dense query, 16 threads: exit $status, plans with Dense Aggregate $(grep -c 'Dense Aggregate' $r/dense16.txt)"
echo "thread reports: $(cat $r/report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
cat $r/report* 2>/dev/null | grep -v ^ThreadSanitizer | awk '{ s[$2] += $1; n++ } END { for (k in s) printf "%d lines in the reports, matched suppressions: %d %s\n", n, s[k], k }' > $r/tsan-suppression-summaries.txt
cat $r/tsan-suppression-summaries.txt
tail -1 $r/dense16.txt
unset TSAN_OPTIONS
rm -rf $e/build-tsan $e/project-tsan
grep -q "^0 failures" $r/tsan.txt && ! grep -qs 'WARNING: ThreadSanitizer' $r/report* || { echo "STOP: TSan failed or reported"; exit 1; }
rm -f $r/report*

lock
(cd $e/source && PATH=$HOME/autoresearch/dse-build/tools-venv/bin:$PATH timeout -k 30 3600 make daily > $r/daily.log 2>&1 9>&-); status=$?
unlock
echo "make daily: exit $status"; grep -E "tests passed|tests failed|daily passed" $r/daily.log
[ $status = 0 ] || { tail -30 $r/daily.log; echo "STOP: daily failed"; exit 1; }

exec 9>&-
cd $e
{ echo "threads,query,rounds,executions,measure"
  for q in dense_three_columns tpch21 tpch18 tpch13; do echo "1,$q,10,3,time-only"; done
  echo "16,dense_three_columns,10,3,time-only"; } > plan-timing.csv
{ date --iso-8601=seconds; uptime; } > environment.txt
timeout -k 30 5400 $e/source/research/run_gate.sh plan-timing.csv $d/e124/queries.tsv timing each \
  $d/bin/packed10 $d/bin/packed11 $d/bin/packed10-control > timing.log 2>&1 || { tail -20 timing.log; echo "STOP: timing failed"; exit 1; }
{ date --iso-8601=seconds; uptime; } >> environment.txt
python3 -I - timing/times.csv <<'PY' | tee result.txt
import csv, statistics, sys

executions = {}
with open(sys.argv[1], newline="") as file:
    for row in csv.DictReader(file):
        key = (row["threads"], row["query"], int(row["round"]), row["binary"])
        executions.setdefault(key, []).append(int(row["microseconds"]))
start = {key: statistics.median(times) for key, times in executions.items()}
print("threads,query,binary,pairs,packed10_ms,median_ratio,smallest_ratio,largest_ratio")
for threads, query in dict.fromkeys((t, q) for t, q, _, _ in start):
    rounds = sorted({r for t, q, r, _ in start if (t, q) == (threads, query)})
    base = statistics.median(start[threads, query, r, "packed10"] for r in rounds)
    for binary in ("packed11", "packed10-control"):
        ratios = [start[threads, query, r, binary] / start[threads, query, r, "packed10"] for r in rounds]
        print(f"{threads},{query},{binary},{len(ratios)},{base / 1000:.1f},{statistics.median(ratios):.3f},"
              f"{min(ratios):.3f},{max(ratios):.3f}")
PY
wc -l timing/discarded.csv
echo "merged done"
