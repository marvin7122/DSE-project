#!/usr/bin/env bash
# Batch 36 (E030): the build throughput figure again, with the code after E041 and E056.
set -uo pipefail
q=$HOME/autoresearch/queue-2026-12-23; r=$q/results; s=$q/src/e056b; o=$r/figure12; mkdir -p "$o"
(cd "$s" && cmake --build --preset release -j 32 --target build_throughput_bench) > "$r/figure12_build.log" 2>&1 || { echo FAILED build > "$o/failed.txt"; touch "$r/DONE_BATCH36"; exit 1; }
{ date --iso-8601=seconds; uname -r; g++ --version | head -1; uptime; } > "$o/environment.txt"
for run in 1 2 3; do for size in 720720:21 7207200:7 72072000:3; do
  "$s/build/release/bench/build_throughput_bench" --tuples "${size%:*}" --repetitions "${size#*:}" > "$o/figure12_new_${size%:*}_run$run.csv" || echo "FAILED $size $run" >> "$o/failed.txt"
done; done
date --iso-8601=seconds >> "$o/environment.txt"; touch "$r/DONE_BATCH36"
