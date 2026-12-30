#!/usr/bin/env bash
# E119 stage 2, on the server in ~/autoresearch/duckdb: the ten shapes and TPC-H with the gate of E117, whose tool,
# queries and plan are in e117/. Code layouts: e116-f1 to f3 (baseline), e119-r1 to r3 (candidate, from prepare.sh).
set -euo pipefail
cd ~/autoresearch/duckdb
source e115/functions.sh
r=$PWD/e119/stage2; [ ! -e $r ] || { echo "error: $r exists" >&2; exit 1; }
mkdir -p $r
new="../bin/e119-r1 ../bin/e119-r2 ../bin/e119-r3"
cd e117
{ date --iso-8601=seconds; uname -r; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
  (cd ../bin && sha256sum e116-f1 e116-f2 e116-f3 e119-r1 e119-r2 e119-r3); } > $r/environment.txt
./run_gate.sh plan-shapes.csv shapes.tsv $r/shapes each ../bin/e116-f1 ../bin/e116-f2 ../bin/e116-f3 $new
QUERY_GATE=$PWD/query_gate ./run_gate.sh plan-gate.csv tpch.tsv $r/tpch layouts ../bin/e116-f1 $new
./query_gate summary $r/shapes/times.csv e116-f1 e116-f2 e116-f3 e119-r1 e119-r2 e119-r3 > $r/summary-shapes.txt
./query_gate summary $r/tpch/times.csv e116-f1 e119-r1 e119-r2 e119-r3 > $r/summary-tpch.txt
./query_gate judge $r/tpch/times.csv $r/tpch/cycles.csv $r/tpch/plan.csv e116-f1 e119-r1 e119-r2 e119-r3 \
  > $r/judge-tpch.txt || true
echo "== shapes: median of the layouts against e116-f1, baseline and candidate; limit; rule holds"
awk '
  function median(a, b, c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)) }
  NF == 6 && $1 != "threads" { v[$1 " " $2 " " $3] = $6 + 0; shape[$1 " " $2] = 1 }
  END {
    for (key in shape) {
      split(key, part, " ")
      old = median(0, v[key " e116-f2"], v[key " e116-f3"])
      new = median(v[key " e119-r1"], v[key " e119-r2"], v[key " e119-r3"])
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
