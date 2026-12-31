#!/usr/bin/env bash
# E125, stage 2 and 3 (run only after stage 1 printed "checks done"): the ten shapes and TPC-H with the per-query gate,
# three code layouts against packed10; then peak memory; then TPC-H of packed10-control alone, which decides nothing.
# E125: stage 2 again from the TPC-H run on. The first run stopped at tpch9 (1 thread) after 20 disturbed starts in a row,
# while another build ran without the lock; it is kept as tpch-aborted, unread. Same binaries, plan and rules.
set -euo pipefail
cd ~/autoresearch/duckdb
d=$PWD
r=$d/e125/final
# Stage 1 passed: all comparisons, and no TSan warning. Its script stopped at report files that hold only the summary of
# matched suppressions of DuckDB's own list, so its last line is not "checks done".
grep -q "^thread: 0 failures, 534 ok, reports 0$" e125/correct.out &&
  ! grep -q "WARNING: ThreadSanitizer" e125/final/checks/report* || { echo "STOP: stage 1 did not pass"; exit 1; }
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
cd $r
base=$d/bin/packed10
control=$d/bin/packed10-control
new=($d/bin/e125-r1 $d/bin/e125-r2 $d/bin/e125-r3)
names=(e125-r1 e125-r2 e125-r3)
# Second restart. The first one stopped at tpch13 (1 thread) within two minutes, beside an unknown process that kept one
# processor busy; it is kept too, unread. On another stop, record at once who computes.
mv tpch tpch-aborted-2-unknown-process
trap 'status=$?; if ((status != 0)); then { date -u; top -b -n 2 -d 2 -c -w 220 | head -90; } > '"$r"'/abort-processes.txt; fi' EXIT
{ echo "TPC-H restarted $(date --iso-8601=seconds)"; uptime; } >> environment.txt
QUERY_GATE=$r/query_gate ./run_gate.sh $d/e117/plan-gate.csv $d/e117/tpch.tsv tpch layouts $base "${new[@]}"
./query_gate judge tpch/times.csv tpch/cycles.csv tpch/plan.csv packed10 "${names[@]}" > judge-tpch.txt || true
./query_gate summary tpch/times.csv packed10 "${names[@]}" > summary-tpch.txt
touch DONE_tpch
date --iso-8601=seconds >> environment.txt

echo "binary,query,threads,run,peak_kib" > memory.csv
while IFS=$'\t' read -r name file text once; do
  flock 9
  until a=$(awk '/^cpu /{print $2+$3+$4}' /proc/stat); sleep 1; b=$(awk '/^cpu /{print $2+$3+$4}' /proc/stat)
    ((b - a < 30 * $(nproc))); do sleep 10; done
  for threads in 1 16; do for run in 1 2 3; do for binary in packed10 "${names[@]}"; do
    /usr/bin/time -f %M -o time.txt $d/bin/$binary -readonly "$file" ${once:+-c "$once"} -c "SET threads = $threads" \
      -c "SET unchained_join = true" -c "SET unchained_aggregate = true" -c "${text%;}" < /dev/null > /dev/null
    echo "$binary,$name,$threads,$run,$(cat time.txt)" >> memory.csv
  done; done; done
  flock -u 9
  sleep 5
done < <(grep -P '^dense_three_columns\t' $d/e117/shapes.tsv; cat $d/e117/tpch.tsv)
touch DONE_memory

awk -F, -v OFS=, 'NR == 1 { print; next } { $3 = 20; print }' $d/e117/plan-gate.csv > plan-control.csv
./run_gate.sh plan-control.csv $d/e117/tpch.tsv control each $base $control
./query_gate judge control/times.csv control/cycles.csv control/plan.csv packed10 packed10-control > judge-control.txt || true
./query_gate summary control/times.csv packed10 packed10-control > summary-control.txt
date --iso-8601=seconds >> environment.txt
echo "timing done"
