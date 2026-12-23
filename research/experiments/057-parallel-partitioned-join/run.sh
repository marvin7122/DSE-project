#!/usr/bin/env bash
# Batch 37 (E057): the parallel join with and without a partitioned probe side on the TPC-H keys at scale factors 1 and 10.
set -uo pipefail
q=$HOME/autoresearch/queue-2026-12-23; r=$q/results; s=$q/src/e057; o=$r/e057; mkdir -p "$o"
declare -A traces=([sf1]=$HOME/autoresearch/queue-2026-12-22/traces [sf10]=$q/traces-sf10)
note() { printf '%s\t%s\t%s\n' "$1" "$2" "$(TZ=Europe/Berlin date +%T)" >> "$r/status.tsv"; }
(cd "$s" && make daily > "$r/e057_daily.log" 2>&1; note e057_daily $?) & p1=$!
(cd "$s" && { cmake --preset release && cmake --build --preset release -j 12 --target parallel_trace_join_bench; } > "$r/e057_build.log" 2>&1; note e057_build $?) & p2=$!
(cd "$s" && { cmake --preset tsan && cmake --build --preset tsan -j 12 && setarch -R ctest --preset tsan -R 'Partitioned|HashJoin|WorkerTeam'; } > "$r/e057_tsan.log" 2>&1; note e057_tsan $?) & p3=$!
wait $p1 $p2 $p3
{ date --iso-8601=seconds; uname -r; g++ --version | head -1; uptime; } > "$o/environment.txt"
export GLIBC_TUNABLES=glibc.malloc.hugetlb=1
for run in 1 2 3; do for sf in sf1 sf10; do
  while IFS=, read -r trace _ _ _ matches; do
    "$s/build/release/bench/parallel_trace_join_bench" "${traces[$sf]}/$trace.build.u64" "${traces[$sf]}/$trace.probe.u64" "$matches" > "$o/$sf-$trace-run$run.csv" 2>> "$r/stderr37.txt" < /dev/null; note "e057_${sf}_${trace}_$run" $?
  done < <(tail -n +2 "${traces[$sf]}/trace_manifest.csv")
done; done
date --iso-8601=seconds >> "$o/environment.txt"; touch "$r/DONE_BATCH37"
