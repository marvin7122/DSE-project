#!/usr/bin/env bash
# Batch 38 (E058): the parallel partitioned join before (E057) and after the streaming stores, in turn, on the TPC-H keys.
set -uo pipefail
q=$HOME/autoresearch/queue-2026-12-23; r=$q/results; s=$q/src/e058; o=$r/e058; mkdir -p "$o"
declare -A traces=([sf1]=$HOME/autoresearch/queue-2026-12-22/traces [sf10]=$q/traces-sf10)
note() { printf '%s\t%s\t%s\n' "$1" "$2" "$(TZ=Europe/Berlin date +%T)" >> "$r/status.tsv"; }
(cd "$s" && make daily > "$r/e058_daily.log" 2>&1; note e058_daily $?) & p1=$!
(cd "$s" && { cmake --preset release && cmake --build --preset release -j 12 --target parallel_trace_join_bench; } > "$r/e058_build.log" 2>&1; note e058_build $?) & p2=$!
(cd "$s" && { cmake --preset tsan && setarch -R cmake --build --preset tsan -j 12 && setarch -R ctest --preset tsan; } > "$r/e058_tsan.log" 2>&1; note e058_tsan $?) & p3=$!
wait $p1 $p2 $p3
{ date --iso-8601=seconds; uname -r; g++ --version | head -1; uptime; } > "$o/environment.txt"
export GLIBC_TUNABLES=glibc.malloc.hugetlb=1
for run in 1 2 3; do for sf in sf10 sf1; do
  while IFS=, read -r trace _ _ _ matches; do for tree in e057 e058; do
    "$q/src/$tree/build/release/bench/parallel_trace_join_bench" "${traces[$sf]}/$trace.build.u64" "${traces[$sf]}/$trace.probe.u64" "$matches" > "$o/$tree-$sf-$trace-run$run.csv" 2>> "$r/stderr38.txt" < /dev/null; note "${tree}_${sf}_${trace}_$run" $?
  done; done < <(tail -n +2 "${traces[$sf]}/trace_manifest.csv")
done; done
date --iso-8601=seconds >> "$o/environment.txt"; touch "$r/DONE_BATCH38"
