#!/usr/bin/env bash
# E119, on the server in ~/autoresearch/duckdb, before any timing: first the mutant whose filtered search finds nothing,
# which the comparisons with DuckDB must report; only then the three code layouts of the candidate (e119/v-cand), the
# comparisons with layout 1, the counts of the gate before timing, and the micro benchmark of e119/tree. One hold of the
# build lock per build.
set -euo pipefail
cd ~/autoresearch/duckdb
source e115/functions.sh
e=$PWD/e119 # `locked`, `copy_project` and `pad` of e115/functions.sh now work in e119/.
lock=$HOME/autoresearch/dse-build/build.lock

build_release() { # <purpose>
  cmake -S src -B $e/build-release "${options[@]}" -DCMAKE_BUILD_TYPE=Release \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project-$1/duckdb_extension/extension_config.cmake > $e/build-$1.log 2>&1
  cmake --build $e/build-release -j 30 >> $e/build-$1.log 2>&1
}
compare() { # <binary> <output>
  local work
  work=$(mktemp -d /tmp/e119-compare-XXXX)
  $e/v-cand/duckdb_extension/test/compare_joins.sh $1 $work > $2 2>&1 || true
  rm -rf $work
  echo "$(basename $1): $(grep failures $2 || true), $(grep -c ^ok $2) ok, $(grep -c FAILED $2) FAILED lines"
}

mutant_round() {
  copy_project mutant $e/v-cand
  local f=$e/project-mutant/src/bucket_table.h
  sed -i 's/static_cast<std::size_t>(filters_.could_contain(first_buckets\[step_index\], tags\[step_index\]));/0;/' $f
  ! grep -q "filters_.could_contain" $f || { echo "MUTANT NOT CHANGED"; exit 1; }
  copy_project release $e/project-mutant
  build_release release
  cp $e/build-release/duckdb $e/duckdb-mutant
  compare $e/duckdb-mutant $e/mutant.txt
}
if [ ! -e $e/mutant.txt ]; then ( flock 9; mutant_round ) 9>> $lock; sleep 5; fi
grep -q FAILED $e/mutant.txt || { echo "the comparisons do not reach the filtered search"; exit 3; }

layout_round() { # <layout>
  [ ! -e bin/e119-r$1 ] || { echo "error: bin/e119-r$1 exists"; exit 1; }
  copy_project release $e/v-cand
  if [ $1 != 1 ]; then pad release $1; fi
  build_release release
  cp $e/build-release/duckdb bin/e119-r$1
  echo "built e119-r$1 $(sha256sum bin/e119-r$1 | cut -c1-16)"
}
for layout in 1 2 3; do ( flock 9; layout_round $layout ) 9>> $lock; sleep 5; done
rm -rf $e/build-release $e/duckdb-mutant
( flock 9; compare $PWD/bin/e119-r1 $e/compare-r1.txt ) 9>> $lock
sleep 5

tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
count_round() {
  echo "shape binary repetition event count"
  local name repetition v
  for name in sparse_duplicates sparse_ten_percent_match dense_duplicates dense_skewed; do
    echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[$name]};" > $e/query.sql
    for repetition in 1 2 3; do
      for v in e116-f1 e119-r1; do
        perf stat -x , -o $e/counts.txt -e instructions:u,cycles:u -- bin/$v -readonly db/shapes.duckdb < $e/query.sql > /dev/null 2>&1
        awk -F, -v p="$name $v $repetition" '$3 ~ /^(instructions|cycles)/ { print p, $3, $1 }' $e/counts.txt
      done
    done
  done
}
( flock 9; count_round ) 9>> $lock > $e/counts-rebased.log
awk 'NR > 1 { s[$1 " " $4 " " $2] += $5 } END { for (k in s) { split(k, a, " "); if (a[3] == "e116-f1") printf "%s %s %.4f\n", a[1], a[2], s[a[1] " " a[2] " e119-r1"] / s[k] } }' $e/counts-rebased.log | sort
sleep 5

(
  flock 9
  cmake -S $e/tree -B $e/build-micro -G Ninja -DCMAKE_BUILD_TYPE=Release -DDSE_MICRO_BENCH=ON > $e/build-micro.log 2>&1
  grep -o "extension_bench[^ ]*\|dse_micro[a-z_]*" $e/tree/bench/micro/CMakeLists.txt | head -3
  cmake --build $e/build-micro -j 30 --target $(grep -oP "add_executable\(\K[A-Za-z_]+" $e/tree/bench/micro/CMakeLists.txt) >> $e/build-micro.log 2>&1
  echo "micro benchmark compiled: $(grep -c extension_bench $e/build-micro.log) lines name extension_bench"
) 9>> $lock
rm -rf $e/build-micro
echo "prepare done"
