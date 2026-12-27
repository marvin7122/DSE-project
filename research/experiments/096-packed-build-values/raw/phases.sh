#!/usr/bin/env bash
# E096: time of the phases of `dense_orders_three_columns` with 16 threads, `blocks` against the packed tuples, both with the
# timers of ../../095-pages-many-threads/raw/timers.py. 5 processes each, the shape alone in its process, the order alternating.
cd ~/autoresearch/duckdb; rm -f DONE_E096P; trap "touch ~/autoresearch/duckdb/DONE_E096P" EXIT
r=results/e096/phases; mkdir -p $r; tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
name=dense_orders_three_columns
statements() {
  printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = 16;\n" "$tpch"
  for repetition in 0 1 2 3 4 5; do for setting in true false; do
    printf '.timer off\nSET unchained_join = %s;\n.output\n.print @%s,%s,%s\n.output /dev/null\n.timer on\n%s;\n.timer off\n.output\n' "$setting" "$name" "$setting" "$repetition" "${q[$name]}"
  done; done
}
quiet phases
for p in 1 2 3 4 5; do
  if ((p % 2)); then order="blocks-timers packed-timers"; else order="packed-timers blocks-timers"; fi
  for v in $order; do statements | bin/$v -readonly db/shapes.duckdb > $r/$v-$p.out 2>&1; done
done
