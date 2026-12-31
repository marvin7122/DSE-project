#!/usr/bin/env bash
# E125, stage 2 and 3 (run only after stage 1 printed "checks done"): the ten shapes and TPC-H with the per-query gate,
# three code layouts against packed10; then peak memory; then TPC-H of packed10-control alone, which decides nothing.
set -euo pipefail
cd ~/autoresearch/duckdb
d=$PWD
r=$d/e125/final
# Stage 1 passed: all comparisons, and no TSan warning. Its script stopped at report files that hold only the summary of
# matched suppressions of DuckDB's own list, so its last line is not "checks done".
grep -q "^thread: 0 failures, 534 ok, reports 0$" e125/correct.out &&
  ! grep -q "WARNING: ThreadSanitizer" e125/final/checks/report* || { echo "STOP: stage 1 did not pass"; exit 1; }
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -Ie125/frozen/bench \
  e125/frozen/bench/query_gate.cpp -o $r/query_gate
flock -u 9
sleep 5
# run_gate.sh as frozen, with a pause of 5 s between two holds of the lock instead of 2 s.
sed 's/^      sleep 2$/      sleep 5/' e125/frozen/research/run_gate.sh > $r/run_gate.sh
chmod +x $r/run_gate.sh
grep -q "^      sleep 5$" $r/run_gate.sh
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
  (cd bin && sha256sum packed10 packed10-control e125-r1 e125-r2 e125-r3); } > $r/environment.txt

cd $r
base=$d/bin/packed10
control=$d/bin/packed10-control
new=($d/bin/e125-r1 $d/bin/e125-r2 $d/bin/e125-r3)
names=(e125-r1 e125-r2 e125-r3)
./run_gate.sh $d/e117/plan-shapes.csv $d/e117/shapes.tsv shapes each $base $control "${new[@]}"
touch DONE_shapes
for name in "${names[@]}"; do
  echo "== $name"; ./query_gate judge shapes/times.csv shapes/cycles.csv shapes/plan.csv packed10 $name || true
done > judge-shapes.txt
./query_gate summary shapes/times.csv packed10 packed10-control "${names[@]}" > summary-shapes.txt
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
