#!/usr/bin/env bash
# Measure the baseline (experiment 000) on the benchmark server: an A/A comparison of kpi_bench against itself,
# which shows the run-to-run noise that the 2 % decision rule has to exceed, then the paper's figure benchmarks.
#
# usage: research/run_baseline.sh <source-dir-on-server> <result-dir>
set -euo pipefail

source_dir=$1
result_dir=$2
bench_dir=$source_dir/build/release/bench
core=2

mkdir -p "$result_dir"
"$source_dir/research/run_ab.sh" "$result_dir/aa" "$bench_dir" "$bench_dir" 5

taskset -c "$core" "$bench_dir/probe_multiplicity_bench" > "$result_dir/figure3_multiplicity.csv"
taskset -c "$core" "$bench_dir/probe_selectivity_bench" > "$result_dir/figure5_selectivity.csv"
taskset -c "$core" "$bench_dir/filter_false_positive_bench" > "$result_dir/figure7_measured.csv"
"$bench_dir/filter_false_positive_model_bench" > "$result_dir/figure7_model.csv"
echo "done $(date --iso-8601=seconds)" > "$result_dir/DONE"
