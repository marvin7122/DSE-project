#!/usr/bin/env bash
# E124: DuckDB against ours (same binary), TPC-H SF 10 and the ten shapes, then peak memory.
set -euo pipefail
cd ~/autoresearch/duckdb/e124
trap 'touch ~/autoresearch/duckdb/e124/DONE_measure' EXIT
duckdb_root=$HOME/autoresearch/duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -Iv/bench v/bench/query_gate.cpp -o query_gate
flock -u 9
# The wrapper turns both replacements off in the statements that run_gate.sh writes: that is DuckDB.
cat > duckdb <<EOF
#!/bin/sh
sed \
  's/^SET unchained_join = true;\$/SET unchained_join = false;/; \
s/^SET unchained_aggregate = true;\$/SET unchained_aggregate = false;/' | $duckdb_root/bin/packed10 "\$@"
EOF
chmod +x duckdb
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
join='EXPLAIN SELECT count(*) FROM lineitem JOIN orders ON l_orderkey = o_orderkey;'
off=$(printf 'SET unchained_join = true;\n%s\n' "$join" | ./duckdb -readonly $tpch | grep -ci unchained || true)
on=$(printf 'SET unchained_join = true;\n%s\n' "$join" | $duckdb_root/bin/packed10 -readonly $tpch | grep -ci \
  unchained || true)
echo "operators of ours in the plan: wrapper $off, packed10 $on"
((off == 0 && on > 0)) || { echo "STOP: the wrapper does not turn ours off"; exit 1; }
cat ../e117/tpch.tsv ../e117/shapes.tsv > queries.tsv
{ echo "threads,query,rounds,executions,measure"
  while IFS=$'\t' read -r name _; do
    echo "1,$name,20,2,time-only,0.04"; echo "16,$name,20,10,time-only,0.06"
  done < queries.tsv; } > plan.csv
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
  (cd ../bin && sha256sum packed10 packed10-control); } > environment.txt
v/research/run_gate.sh plan.csv queries.tsv main each $PWD/duckdb $duckdb_root/bin/packed10 \
  $duckdb_root/bin/packed10-control
for name in packed10 packed10-control; do
  ./query_gate judge main/times.csv main/cycles.csv main/plan.csv duckdb $name > judge-$name.txt || true
done
./query_gate summary main/times.csv duckdb packed10 packed10-control > summary.txt
date --iso-8601=seconds >> environment.txt
touch DONE_timing

echo "binary,query,threads,run,peak_kib" > memory.csv
while IFS=$'\t' read -r name file text once; do
  flock 9
  until a=$(awk '/^cpu /{print $2+$3+$4}' /proc/stat); sleep 1; b=$(awk '/^cpu /{print $2+$3+$4}' /proc/stat); ((b - \
    a < 30 * $(nproc))); do sleep 10; done
  for threads in 1 16; do for run in 1 2 3; do for binary in duckdb packed10; do
    setting=true; [ $binary = packed10 ] || setting=false
    /usr/bin/time -f %M -o time.txt $duckdb_root/bin/packed10 -readonly "$file" ${once:+-c "$once"} -c \
      "SET threads = $threads" \
      -c "SET unchained_join = $setting" -c "SET unchained_aggregate = $setting" -c "${text%;}" > /dev/null
    echo "$binary,$name,$threads,$run,$(cat time.txt)" >> memory.csv
  done; done; done
  flock -u 9
  sleep 5
done < queries.tsv
echo "measurement done"
