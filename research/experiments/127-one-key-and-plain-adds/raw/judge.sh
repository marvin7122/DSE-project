#!/usr/bin/env bash
# E127: the verdicts of the gate and the summaries from the timing data. Run in the folder of the final measurement.
set -euo pipefail
layouts=(e127-r1 e127-r2 e127-r3)
for stage in shapes tpch; do
  judge() { ./query_gate judge $stage/times.csv $stage/cycles.csv $stage/plan.csv packed10 "$@" || true; }
  judge "${layouts[@]}" > judge-$stage.txt
  for layout in "${layouts[@]}"; do judge $layout > judge-$stage-$layout.txt; done
  judge packed10-control > judge-$stage-control.txt
  ./query_gate summary $stage/times.csv packed10 packed10-control "${layouts[@]}" > summary-$stage.txt
done
# A single layout has a third of the pairs of the targets with 1 thread (queries 13, 18 and 21: 60 planned rounds), and
# the judge gives no estimate from fewer pairs than the plan names. The targets are judged per layout with 20 rounds.
awk -F, -v OFS=, '$1 == 1 && ($2 == "tpch13" || $2 == "tpch18" || $2 == "tpch21") { $3 = 20 } { print }' \
  tpch/plan.csv > plan-tpch-per-layout.csv
for layout in "${layouts[@]}" packed10-control; do
  ./query_gate judge tpch/times.csv tpch/cycles.csv plan-tpch-per-layout.csv packed10 $layout \
    > judge-tpch-targets-$layout.txt || true
done
