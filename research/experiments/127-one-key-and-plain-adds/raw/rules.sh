#!/usr/bin/env bash
# E127: every criterion of the README, from the output of judge.sh and memory.csv. Run in the same folder.
set -euo pipefail
echo "== A and B, targets with 1 thread: upper 95 % limit at most -1.5 % in each layout"
for query in tpch21 tpch18 tpch13; do
  for layout in e127-r1 e127-r2 e127-r3; do
    awk -v q=$query -v l=$layout '$1 == 1 && $2 == q { print q, l, "rounds", $4, "slowdown", $5, "interval", $6, $7,
      ($7 + 0 <= -1.5 ? "holds" : "BROKEN") }' judge-tpch-targets-$layout.txt
  done
done
echo "== per-query gate over the three layouts"
awk 'NF >= 9 && $1 != "threads" {
  q = $2; t = $1
  rule = "other"
  if ((q == "tpch4" || q == "tpch20")) rule = "A"
  else if (q == "tpch21") rule = (t == 1 ? "A-target" : "A-query")
  else if (q == "tpch13" || q == "tpch18") rule = (t == 1 ? "B-target" : "B")
  else if (q == "tpch15" || q == "tpch17") rule = "B"
  print rule, $0 }' judge-tpch.txt | sort -k1,1 -s
grep objections judge-tpch.txt judge-tpch-control.txt
echo "== shapes: median of the layouts against packed10, limit 1.5 % (1 thread), 3 % (16 threads)"
awk '$3 ~ /^e127-r|^packed10-control/ && NF == 6 { v[$1 " " $2 " " $3] = $6 + 0; shape[$1 " " $2] = 1 }
  function median(a, b, c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)) }
  END { for (key in shape) {
    split(key, p, " "); a = v[key " e127-r1"]; b = v[key " e127-r2"]; c = v[key " e127-r3"]
    limit = p[1] == 1 ? 1.5 : 3; m = median(a, b, c)
    printf "%s %s r1 %+.2f r2 %+.2f r3 %+.2f median %+.2f copy %+.2f %s\n", p[1], p[2], a, b, c, m,
      v[key " packed10-control"], (m <= limit ? "holds" : "BROKEN") } }' summary-shapes.txt | sort -k1,1n -k2
echo "== TPC-H totals: median of the layouts at most 1.005"
grep ^total summary-tpch.txt
awk '/^total/ && $4 ~ /^e127-r/ { v[$2] = v[$2] " " $5 }
  END { for (t in v) { split(v[t], x, " "); a = x[1]; b = x[2]; c = x[3]
    m = a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b))
    printf "%s threads median %.4f %s\n", t, m, (m <= 1.005 ? "holds" : "BROKEN") } }' summary-tpch.txt
echo "== peak memory: median of 3 runs, every layout against packed10, at most 1.04"
awk -F, 'NR > 1 { key = $2 " " $3 " " $1; n[key]++; val[key, n[key]] = $5; cell[$2 " " $3] = 1 }
  function med(key,   a, b, c) { a = val[key, 1] + 0; b = val[key, 2] + 0; c = val[key, 3] + 0
    return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)) }
  END { worst = 0; broken = 0; cells = 0
    for (k in cell) for (i = 1; i <= 3; i++) { ratio = med(k " e127-r" i) / med(k " packed10"); cells++
      if (ratio > worst) { worst = ratio; at = k " r" i }
      if (ratio > 1.04) { broken++; print "BROKEN", k, "r" i, ratio } }
    printf "cells %d, over 1.04: %d, largest %.4f at %s\n", cells, broken, worst, at }' memory.csv
