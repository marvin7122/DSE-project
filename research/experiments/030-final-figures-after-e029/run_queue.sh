#!/usr/bin/env bash
# Run E037, E030, E031, E034, E042, E033 and E032 unattended in one reserved slot on the benchmark server.
#
# usage: run_queue.sh <queue-dir> <deadline, as `date -d` reads it>
#   <queue-dir>  holds src/{main,e031,e032,e033,e034,e037,e042,real-main,real-e037}, third/{codspeed-cpp,instrument-hooks} and traces/; gets results/
#
# One job at a time, so no build and no other job disturbs a measurement. A failed job does not stop the queue.
# Every job is killed at the deadline, and none starts in the last 10 minutes. Outcome per job: results/status.tsv.
set -uo pipefail

queue_dir=$(realpath "$1")
deadline=$(date -d "$2" +%s)
src=$queue_dir/src
results=$queue_dir/results
mkdir -p "$results"
[[ -e $results/status.tsv ]] || printf 'job\texit\tseconds\n' > "$results/status.tsv"

build_release() {
  (cd "$1" && cmake --preset release > /dev/null && cmake --build --preset release -j 32)
}

# The probe benchmarks run as in E010 and E024: pinned to core 2, with huge pages for all tables.
run_pinned() {
  GLIBC_TUNABLES=glibc.malloc.hugetlb=1 taskset -c 2 "$@"
}

job_e037_ab() {
  build_release "$src/main" && "$src/e037/research/run_experiment.sh" "$src/e037" "$src/main" "$results/e037"
}

# Both code states alternate, so the figures exist whether E037 is kept or not.
job_e030_figures() {
  local run size tree bench out
  build_release "$src/main" && build_release "$src/e037" || return 1
  for tree in main e037; do
    mkdir -p "$results/e030-$tree"
    { date --iso-8601=seconds; uname -r; lscpu; free -h; g++ --version | head -1; uptime; } \
      > "$results/e030-$tree/environment.txt"
  done
  for run in 1 2 3; do
    for size in 720720:21 7207200:7 72072000:3; do
      for tree in main e037; do
        "$src/$tree/build/release/bench/build_throughput_bench" --tuples "${size%:*}" --repetitions "${size#*:}" \
          > "$results/e030-$tree/figure12_new_${size%:*}_run$run.csv" || return 1
      done
    done
    for tree in main e037; do
      bench=$src/$tree/build/release/bench out=$results/e030-$tree
      run_pinned "$bench/probe_multiplicity_bench" > "$out/figure3_run$run.csv" || return 1
      run_pinned "$bench/probe_selectivity_bench" > "$out/figure5_run$run.csv" || return 1
    done
  done
  for tree in main e037; do
    bench=$src/$tree/build/release/bench out=$results/e030-$tree
    taskset -c 2 "$bench/filter_false_positive_bench" > "$out/figure7_measured.csv" || return 1
    "$bench/filter_false_positive_model_bench" > "$out/figure7_model.csv" || return 1
  done
}

# usage: run_sizes <tree> <benchmark>: 3 runs each with the paper's table size and a table beyond the L3 cache.
run_sizes() {
  local run tuples
  build_release "$src/$1" || return 1
  mkdir -p "$results/$1"
  for run in 1 2 3; do
    for tuples in 720720 7207200; do
      run_pinned "$src/$1/build/release/bench/$2" --tuples "$tuples" > "$results/$1/${2}_${tuples}_run$run.csv" || return 1
    done
  done
}
job_e031_skew() { run_sizes e031 skew_bench; }
job_e032_order() { run_sizes e032 input_order_bench; }
job_e034_join() { run_sizes e034 join_bench; }

job_e042_swiss() {
  mkdir -p "$results/e042"
  (cd "$src/e042" && cmake --preset micro -DFETCHCONTENT_SOURCE_DIR_GOOGLE_BENCHMARK="$queue_dir/third/codspeed-cpp" \
    -DFETCHCONTENT_SOURCE_DIR_INSTRUMENT_HOOKS_REPO="$queue_dir/third/instrument-hooks" > /dev/null && cmake --build --preset micro -j 32) || return 1
  run_pinned "$(find "$src/e042/build" -name dse_micro_bench -type f | head -1)" --benchmark_repetitions=9 \
    --benchmark_enable_random_interleaving=true --benchmark_out_format=csv --benchmark_out="$results/e042/micro.csv"
}

job_e033_tpch() {
  local run trace matches
  build_release "$src/e033" || return 1
  mkdir -p "$results/e033"
  cp "$queue_dir/traces/trace_manifest.csv" "$results/e033/"
  for run in 1 2 3; do
    while IFS=$'\t' read -r trace matches; do
      run_pinned "$src/e033/build/release/bench/tpch_replay_bench" "$queue_dir/traces/$trace.build.u64" \
        "$queue_dir/traces/$trace.probe.u64" "$matches" > "$results/e033/${trace}_run$run.csv" || return 1
    done < "$queue_dir/traces/pairs.tsv"
  done
}

# E037 against the current hash on skewed keys, input orders and TPC-H keys. Both trees hold the same benchmarks and
# differ only in the hash. The trees alternate within a round, so that slow drift hits both.
job_e037_realistic() {
  local round tree tuples benchmark trace matches bench out
  for tree in real-main real-e037; do
    build_release "$src/$tree" || return 1
    mkdir -p "$results/$tree"
  done
  for round in 1 2 3 4 5; do
    for tree in real-main real-e037; do
      bench=$src/$tree/build/release/bench out=$results/$tree
      while IFS=$'\t' read -r trace matches; do
        run_pinned "$bench/tpch_replay_bench" "$queue_dir/traces/$trace.build.u64" "$queue_dir/traces/$trace.probe.u64" \
          "$matches" > "$out/tpch_${trace}_run$round.csv" || return 1
      done < "$queue_dir/traces/pairs.tsv"
    done
    for benchmark in skew_bench input_order_bench; do
      for tuples in 720720 7207200; do
        # Three rounds of the large tables are enough for a median and fit into the slot.
        if ((tuples > 720720 && round > 3)); then continue; fi
        for tree in real-main real-e037; do
          run_pinned "$src/$tree/build/release/bench/$benchmark" --tuples "$tuples" \
            > "$results/$tree/${benchmark}_${tuples}_run$round.csv" || return 1
        done
      done
    done
  done
}

export src results queue_dir
export -f $(compgen -A function)
for job in ${QUEUE_JOBS:-e037_ab e030_figures e031_skew e034_join e042_swiss e033_tpch e032_order e037_realistic}; do
  start=$(date +%s)
  remaining=$((deadline - start))
  if ((remaining < 600)); then
    printf '%s\tskipped\t0\n' "$job" >> "$results/status.tsv"
    continue
  fi
  timeout -k 5 "$remaining" bash -c "set -o pipefail; job_$job" > "$results/$job.log" 2>&1 < /dev/null
  printf '%s\t%s\t%s\n' "$job" $? $(($(date +%s) - start)) >> "$results/status.tsv"
done
touch "$results/DONE"
