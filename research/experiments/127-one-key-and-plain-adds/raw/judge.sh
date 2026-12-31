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
