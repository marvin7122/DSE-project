#!/usr/bin/env bash
# E127, final checks on the frozen source (e127/frozen, commit 1a842b4): the three code layouts bin/e127-r1 to r3 (padding
# of E104 and E115, r1 is the plain build), compare_joins.sh with r1, equal results of every timed query with every
# layout, ASan with UBSan and TSan. One hold of the build lock per build and per run, every step with a time limit; no
# child keeps the lock's descriptor. Prints "STOP: ..." and ends at the first failure.
source ~/autoresearch/duckdb/e127/functions.sh
cd $d
source e115/functions.sh # pad
e=$d/e127
options=(-G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0)
r=$e/final/checks; mkdir -p $r
trap 'touch $e/DONE_final_checks' EXIT

project() { # <purpose>
  rm -rf $e/project-$1; mkdir -p $e/project-$1; cp -r $e/frozen/src $e/frozen/duckdb_extension $e/project-$1/
  find $e/project-$1 -type f -exec touch {} +
}
limited_build() { # <purpose> <log> <runner or env> <cmake option>...
  local purpose=$1 log=$2 runner=$3; shift 3
  timeout -k 30 3600 $runner cmake -S $d/src "${options[@]}" -B $e/build-$purpose \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project-$purpose/duckdb_extension/extension_config.cmake "$@" > $e/build-$log.log 2>&1 9>&- &&
    timeout -k 30 3600 $runner cmake --build $e/build-$purpose -j 30 >> $e/build-$log.log 2>&1 9>&- ||
    { echo "STOP: BUILD FAILED $log"; exit 1; }
}
limited_compare() { # <time limit> <runner> <shell> <project> <output>
  local work
  work=$(mktemp -d /tmp/e127-final-XXXX)
  JOBS=8 timeout -k 30 $1 $2 $e/$4/duckdb_extension/test/compare_joins.sh $3 $work > $5 2>&1 9>&- || true
  rm -rf $work
}

for layout in 1 2 3; do
  [ ! -e bin/e127-r$layout ] || { echo "STOP: bin/e127-r$layout exists"; exit 1; }
  lock; project release
  [ $layout = 1 ] || pad release $layout
  limited_build release r$layout env -DCMAKE_BUILD_TYPE=Release
  cp -n $e/build-release/duckdb bin/e127-r$layout
  unlock
  echo "built e127-r$layout $(sha256sum bin/e127-r$layout | cut -c1-16) $(date +%T)"
done
lock; limited_compare 1800 env $d/bin/e127-r1 project-release $r/release-r1.txt; unlock
summary release-r1 $r/release-r1.txt
grep -q "^0 failures" $r/release-r1.txt || { echo "STOP: release comparisons failed"; exit 1; }

# Every timed query and shape gives with 1 and 16 threads the same result with every layout as with packed10.
: > $r/results.txt
result() { # <binary> <threads> <database> <statements> <query>
  timeout -k 10 600 $d/bin/$1 -readonly -csv "$3" ${4:+-c "$4"} -c "SET threads = $2" -c "SET unchained_join = true" \
    -c "SET unchained_aggregate = true" -c "${5%;}" 9>&- | LC_ALL=C sort | sha256sum
}
lock
while IFS=$'\t' read -r name file text once; do
  for threads in 1 16; do
    expected=$(result packed10 $threads "$file" "$once" "$text")
    for layout in 1 2 3; do
      if [ "$(result e127-r$layout $threads "$file" "$once" "$text")" = "$expected" ]; then
        echo "same result: e127-r$layout $name $threads" >> $r/results.txt
      else
        echo "DIFFERENT result: e127-r$layout $name $threads" >> $r/results.txt
      fi
    done
  done
done < <(cat e117/shapes.tsv e117/tpch.tsv)
unlock
echo "equal results: $(grep -c ^same $r/results.txt), different: $(grep -c ^DIFFERENT $r/results.txt)"
! grep -q ^DIFFERENT $r/results.txt || { echo "STOP: results differ"; exit 1; }

lock; project asan; limited_build asan asan env "${asan[@]}"; unlock
lock; ASAN_OPTIONS=detect_leaks=0 limited_compare 2400 env $e/build-asan/duckdb project-asan $r/asan.txt; unlock
echo "instrumented $(nm $e/build-asan/duckdb | grep -c __asan_report)"
summary address/undefined $r/asan.txt
rm -rf $e/build-asan $e/project-asan
grep -q "^0 failures" $r/asan.txt || { echo "STOP: ASan comparisons failed"; exit 1; }

lock; project tsan; limited_build tsan tsan "setarch -R" "${tsan[@]}"; unlock
echo "instrumented symbols: $(nm $e/build-tsan/duckdb | grep -c __tsan_)"
rm -f $r/report*
export TSAN_OPTIONS="suppressions=$d/src/.sanitizer-thread-suppressions.txt print_suppressions=1 exitcode=66 second_deadlock_stack=1 log_path=$r/report"
lock; limited_compare 2400 "setarch -R" $e/build-tsan/duckdb project-tsan $r/tsan.txt; unlock
summary thread $r/tsan.txt
lock; timeout -k 30 600 setarch -R $e/build-tsan/duckdb -csv -c "$(cat $e/dense.sql)" > $r/dense16.txt 2>&1 9>&-; status=$?; unlock
echo "dense query, 16 threads: exit $status, dense aggregate in plan $(grep -ci dense_aggregate $r/dense16.txt)"
echo "thread reports: $(cat $r/report* 2>/dev/null | grep -c 'WARNING: ThreadSanitizer')"
tail -1 $r/dense16.txt
rm -rf $e/build-tsan $e/project-tsan
grep -q "^0 failures" $r/tsan.txt && ! grep -qs 'WARNING: ThreadSanitizer' $r/report* || { echo "STOP: TSan failed or reported"; exit 1; }
echo "checks done"
