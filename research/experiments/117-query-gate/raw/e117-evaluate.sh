#!/usr/bin/env bash
# Runs on the server, in the directory that holds query_gate, shapes/ and tpch/: apply the rules of part B.
set -euo pipefail
./query_gate summary shapes/times.csv packed6 e115-old2 e115-old3 e115-final e115-new2 e115-new3 > summary-shapes.txt
echo "== shapes: change against packed6 in percent; median of the layouts of main and of the source; limit; rule holds"
awk '
  function median(a, b, c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)) }
  NF == 6 && $1 != "threads" { v[$1 " " $2 " " $3] = $6 + 0; shape[$1 " " $2] = 1 }
  END {
    for (key in shape) {
      split(key, part, " ")
      old = median(0, v[key " e115-old2"], v[key " e115-old3"])
      new = median(v[key " e115-final"], v[key " e115-new2"], v[key " e115-new3"])
      if (part[2] == "sparse_duplicates") { limit = part[1] == 1 ? -4 : old } else { limit = part[1] == 1 ? 1.5 : 3 }
      printf "%s %s main %+.2f source %+.2f (%+.2f %+.2f %+.2f) limit %+.2f %s\n", part[1], part[2], old, new,
        v[key " e115-final"], v[key " e115-new2"], v[key " e115-new3"], limit, (new <= limit ? "holds" : "BROKEN")
    }
  }' summary-shapes.txt | sort -k1,1n -k2
./query_gate summary tpch/times.csv packed6 e115-final e115-new2 e115-new3 > summary-tpch.txt
echo "== TPC-H totals"; grep ^total summary-tpch.txt
awk '/^total/ { v[$2] = v[$2] " " $5 } END { for (t in v) { n = split(v[t], a, " ")
  m = a[1] > a[2] ? (a[2] > a[3] ? a[2] : (a[1] > a[3] ? a[3] : a[1])) : (a[1] > a[3] ? a[1] : (a[2] > a[3] ? a[3] : a[2]))
  printf "threads %s median of %d layouts %.4f limit 1.0050 %s\n", t, n, m, (n == 3 && m <= 1.005 ? "holds" : "BROKEN") } }' summary-tpch.txt
echo "== TPC-H gate"
./query_gate judge tpch/times.csv tpch/cycles.csv tpch/plan.csv packed6 e115-final e115-new2 e115-new3 > judge-tpch.txt || true
cat judge-tpch.txt
cat shapes/discarded-per-binary.csv tpch/discarded-per-binary.csv
