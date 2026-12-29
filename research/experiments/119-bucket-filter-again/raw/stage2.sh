#!/usr/bin/env bash
# E119 stage 2, on the server in ~/autoresearch/duckdb: build the code layouts 2 and 3 of the candidate (those of the
# baseline are e115-new2 and e115-new3), then the ten shapes and TPC-H with the gate of E117, whose tool, queries and
# plan are in e117/.
set -euo pipefail
cd ~/autoresearch/duckdb
source e115/functions.sh
r=$PWD/e119/stage2; [ ! -e $r ] || { echo "error: $r exists" >&2; exit 1; }
e=$PWD/e119 # `locked`, `copy_project`, `pad` and `build` of e115/functions.sh now work in e119/.
build_layout() { # <layout>
  [ ! -e bin/e119-new$1 ] || return 0
  copy_project release $e/v-cand
  pad release $1
  cmake -S src -B $e/build-release "${options[@]}" -DCMAKE_BUILD_TYPE=Release \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project-release/duckdb_extension/extension_config.cmake > $e/build-new$1.log 2>&1
  cmake --build $e/build-release -j 30 >> $e/build-new$1.log 2>&1
  cp $e/build-release/duckdb bin/e119-new$1
}
for layout in 2 3; do locked build_layout $layout; done
rm -rf $e/build-release

mkdir -p $r
new="../bin/e119-cand ../bin/e119-new2 ../bin/e119-new3"
cd e117
{ date --iso-8601=seconds; uname -r; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
  (cd ../bin && sha256sum e115-final e115-new2 e115-new3 e119-cand e119-new2 e119-new3); } > $r/environment.txt
./run_gate.sh plan-shapes.csv shapes.tsv $r/shapes each ../bin/e115-final ../bin/e115-new2 ../bin/e115-new3 $new
QUERY_GATE=$PWD/query_gate ./run_gate.sh plan-gate.csv tpch.tsv $r/tpch layouts ../bin/e115-final $new
./query_gate summary $r/shapes/times.csv e115-final e115-new2 e115-new3 e119-cand e119-new2 e119-new3 > $r/summary-shapes.txt
./query_gate summary $r/tpch/times.csv e115-final e119-cand e119-new2 e119-new3 > $r/summary-tpch.txt
./query_gate judge $r/tpch/times.csv $r/tpch/cycles.csv $r/tpch/plan.csv e115-final e119-cand e119-new2 e119-new3 \
  > $r/judge-tpch.txt || true
echo "== shapes: median of the layouts against e115-final, baseline and candidate; limit; rule holds"
awk '
  function median(a, b, c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)) }
  NF == 6 && $1 != "threads" { v[$1 " " $2 " " $3] = $6 + 0; shape[$1 " " $2] = 1 }
  END {
    for (key in shape) {
      split(key, part, " ")
      old = median(0, v[key " e115-new2"], v[key " e115-new3"])
      new = median(v[key " e119-cand"], v[key " e119-new2"], v[key " e119-new3"])
      limit = part[2] == "sparse_ten_percent_match" ? 0 : (part[1] == 1 ? 1.5 : 3)
      printf "%s %s baseline %+.2f candidate %+.2f difference %+.2f limit %+.2f %s\n", part[1], part[2], old, new,
        new - old, limit, (new - old <= limit ? "holds" : "BROKEN")
    }
  }' $r/summary-shapes.txt | sort -k1,1n -k2
echo "== TPC-H totals"
awk '/^total/ { v[$2] = v[$2] " " $5 } END { for (t in v) { n = split(v[t], a, " ")
  m = a[1] > a[2] ? (a[2] > a[3] ? a[2] : (a[1] > a[3] ? a[3] : a[1])) : (a[1] > a[3] ? a[1] : (a[2] > a[3] ? a[3] : a[2]))
  printf "threads %s median of %d layouts %.4f limit 1.0050 %s\n", t, n, m, (n == 3 && m <= 1.005 ? "holds" : "BROKEN") } }' \
  $r/summary-tpch.txt
grep -v " within$" $r/judge-tpch.txt
echo "stage 2 done"
