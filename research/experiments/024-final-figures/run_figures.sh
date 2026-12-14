#!/bin/bash
# Run the figure benchmarks. Arguments: the old source tree, the current source tree, the directory for the results.
set -euo pipefail
old_dir=$1 new_dir=$2 result_dir=$3
mkdir -p "$result_dir"
for tree in "$old_dir" "$new_dir"; do
  (cd "$tree" && cmake --preset release > /dev/null && cmake --build --preset release -j 16 > build.log 2>&1) || { grep error "$tree/build.log" >&2; exit 1; }
done
{ date --iso-8601=seconds; uname -r; lscpu | grep 'Model name'; uptime; } > "$result_dir/environment.txt"
for run in 1 2 3; do
  for size in 720720:21 7207200:7 72072000:3; do
    tuples=${size%:*} repetitions=${size#*:}
    "$old_dir/build/release/bench/build_throughput_bench" --tuples "$tuples" --repetitions "$repetitions" > "$result_dir/figure12_old_${tuples}_run$run.csv"
    "$new_dir/build/release/bench/build_throughput_bench" --tuples "$tuples" --repetitions "$repetitions" > "$result_dir/figure12_new_${tuples}_run$run.csv"
  done
  export GLIBC_TUNABLES=glibc.malloc.hugetlb=1
  taskset -c 2 "$new_dir/build/release/bench/probe_multiplicity_bench" > "$result_dir/figure3_run$run.csv"
  taskset -c 2 "$new_dir/build/release/bench/probe_selectivity_bench" > "$result_dir/figure5_run$run.csv"
  unset GLIBC_TUNABLES
done
taskset -c 2 "$new_dir/build/release/bench/filter_false_positive_bench" > "$result_dir/figure7_measured.csv"
"$new_dir/build/release/bench/filter_false_positive_model_bench" > "$result_dir/figure7_model.csv"
