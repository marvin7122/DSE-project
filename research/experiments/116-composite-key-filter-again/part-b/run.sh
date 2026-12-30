#!/usr/bin/env bash
# E116 part B: build the six binaries, then memory, the shapes and TPC-H with the gate of E117, then the sanitizers.
set -euo pipefail
cd ~/autoresearch/duckdb
trap 'touch ~/autoresearch/duckdb/e116/DONE_partb' EXIT
source e116/functions.sh
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
for spec in "packed7 v-base 1" "e116-base2 v-base 2" "e116-base3 v-base 3" "e116-f1 v-new 1" "e116-f2 v-new 2" "e116-f3 v-new 3"; do
  read -r name source_copy layout <<< "$spec"
  flock 9; build "$name" "e116/$source_copy" "$layout"; flock -u 9; sleep 5
done
[ ! -e bin/packed7-control ] && cp bin/packed7 bin/packed7-control
rm -rf e116/build-release e116/project-release
binaries=(packed7 e116-base2 e116-base3 e116-f1 e116-f2 e116-f3)
{ date --iso-8601=seconds; uname -r; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
  (cd bin && sha256sum "${binaries[@]}" packed7-control); } > e116/environment.txt

tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
echo "binary,query,threads,run,peak_kib" > e116/memory.csv
flock 9
for number in 9 20; do
  query=$(bin/packed7 -noheader -list "$tpch" -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $number")
  for threads in 1 16; do for run in 1 2 3; do for binary in "${binaries[@]}"; do
    /usr/bin/time -f %M -o e116/time.txt "bin/$binary" -readonly "$tpch" -c "SET threads = $threads" -c "SET unchained_join = true" \
      -c "SET unchained_aggregate = true" -c "${query%;}" > /dev/null
    echo "$binary,$number,$threads,$run,$(cat e116/time.txt)" >> e116/memory.csv
  done; done; done
done
flock -u 9; exec 9>&-

cd e116
candidates=(../bin/e116-f1 ../bin/e116-f2 ../bin/e116-f3)
../e117/run_gate.sh ../e117/plan-shapes.csv ../e117/shapes.tsv shapes each ../bin/packed7 ../bin/e116-base2 ../bin/e116-base3 "${candidates[@]}"
touch DONE_shapes
QUERY_GATE=$PWD/../e117/query_gate ../e117/run_gate.sh ../e117/plan-gate.csv ../e117/tpch.tsv tpch layouts ../bin/packed7 "${candidates[@]}"
touch DONE_timing
cd ..
bash e116/checks.sh > e116/checks.log 2>&1
