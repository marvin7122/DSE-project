#!/usr/bin/env bash
# Batch 22 (E030): the figures and the realistic workloads of the report, measured with commit dd96d2f.
set -uo pipefail
q=$HOME/autoresearch/queue-2026-12-22; r=$q/results; b=$q/src/final/build/release/bench; o=$r/final; mkdir -p "$o"
until [ -e "$r/DONE_BATCH21" ]; do sleep 5; done
(cd "$q/src/final" && cmake --preset release && cmake --build --preset release -j 32) > "$r/final_build.log" 2>&1 || { echo "FAILED build" > "$o/failed.txt"; touch "$r/DONE_BATCH22"; exit 1; }
{ date --iso-8601=seconds; echo "commit dd96d2f"; uname -r; lscpu; free -h; g++ --version | head -1; uptime; } > "$o/environment.txt"
pinned() { GLIBC_TUNABLES=glibc.malloc.hugetlb=1 taskset -c 2 "$@"; }
failed() { echo "FAILED $1" >> "$o/failed.txt"; }
for run in 1 2 3; do
  for size in 720720:21 7207200:7 72072000:3; do
    "$b/build_throughput_bench" --tuples "${size%:*}" --repetitions "${size#*:}" > "$o/figure12_new_${size%:*}_run$run.csv" || failed "figure12 $size $run"
  done
  pinned "$b/probe_multiplicity_bench" > "$o/figure3_run$run.csv" || failed "figure3 $run"
  pinned "$b/probe_selectivity_bench" > "$o/figure5_run$run.csv" || failed "figure5 $run"
  while IFS=$'\t' read -r trace matches; do
    pinned "$b/tpch_replay_bench" "$q/traces/$trace.build.u64" "$q/traces/$trace.probe.u64" "$matches" > "$o/tpch_${trace}_run$run.csv" || failed "tpch $trace $run"
  done < "$q/traces/pairs.tsv"
  for n in 720720 7207200; do for t in join_bench skew_bench input_order_bench batched_probe_bench; do
    pinned "$b/$t" --tuples $n > "$o/${t}_${n}_run$run.csv" || failed "$t $n $run"
  done; done
done
taskset -c 2 "$b/filter_false_positive_bench" > "$o/figure7_measured.csv" || failed figure7
"$b/filter_false_positive_model_bench" > "$o/figure7_model.csv" || failed figure7_model
date --iso-8601=seconds >> "$o/environment.txt"
touch "$r/DONE_BATCH22"
