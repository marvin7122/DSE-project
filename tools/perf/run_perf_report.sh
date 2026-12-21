#!/usr/bin/env bash
# Produce a performance report in one directory: the KPIs of `kpi_bench`, the data of the paper's Figures 3, 5, 7 and
# 12, the environment, and, where `perf` works, hardware counters and a CPU profile with a flame graph.
# `tools/perf/plot_figures.py <out-dir>` then adds plots and `summary.md`.
#
# usage: tools/perf/run_perf_report.sh <bench-dir> <out-dir> [--quick | --full]
#   <bench-dir>  the Release benchmark binaries (build/release/bench)
#   <out-dir>    result directory, created if missing
#   --quick      1 KPI run, Figure 12 with 720'720 and 7'207'200 tuples, fewer repetitions (CI)
#   --full       3 KPI runs, Figure 12 also with 72'072'000 tuples, the repetitions of experiment 024 (default)
#
# Environment:
#   PROFILE_BENCH_DIR  binaries for `perf record`, ideally the `profile` preset with frame pointers (default: <bench-dir>)
#   FLAMEGRAPH_DIR     a checkout of github.com/brendangregg/FlameGraph; without it, no flame graph
#
# The same script runs in the `perf` workflow on GitHub-hosted runners and on the benchmark server
# (`research/bench_server.sh report`). Only server numbers count as evidence: runners are shared virtual machines
# with 4 CPUs, so their numbers are for trends and smoke tests.
set -euo pipefail

bench_dir=$(realpath "$1")
out_dir=$2
mode=${3:---full}
profile_bench_dir=$(realpath "${PROFILE_BENCH_DIR:-$bench_dir}")
case "$mode" in
  --quick) kpi_runs=1 figure_runs=1 sizes=(720720:7 7207200:3) ;;
  --full) kpi_runs=3 figure_runs=3 sizes=(720720:21 7207200:7 72072000:3) ;;
  *) echo "usage: $0 <bench-dir> <out-dir> [--quick | --full]" >&2; exit 2 ;;
esac
core=2  # The core of research/run_ab.sh.
[ "$(nproc)" -gt "$core" ] || core=0
mkdir -p "$out_dir"
cd "$out_dir"

step() { echo "== $*" >&2; }

step "environment"
{
  echo "date: $(date --iso-8601=seconds)"
  if git -C "$bench_dir" rev-parse HEAD > /dev/null 2>&1; then
    echo "commit: $(git -C "$bench_dir" rev-parse HEAD)$(git -C "$bench_dir" diff --quiet HEAD || echo "-dirty")"
  else
    echo "commit: ${GITHUB_SHA:-unknown}"
  fi
  echo "mode: ${mode#--}"
  echo "kernel: $(uname -r)"
  echo "cpu: $(lscpu | sed -n 's/^Model name: *//p' | head -1)"
  echo "cpus: $(nproc)"
  echo "l3: $(lscpu | sed -n 's/^L3 cache: *//p')"
  echo "memory: $(free -g | awk '/^Mem:/{print $2 " GiB"}')"
  echo "compiler: $(sed -n 's/^CMAKE_CXX_COMPILER:[A-Z]*=//p' "$bench_dir/../CMakeCache.txt" 2>/dev/null | head -1)"
  echo "transparent_huge_pages: $(cat /sys/kernel/mm/transparent_hugepage/enabled 2>/dev/null || echo unknown)"
  echo "perf_event_paranoid: $(cat /proc/sys/kernel/perf_event_paranoid 2>/dev/null || echo unknown)"
  echo "load_before: $(cut -d' ' -f1-3 /proc/loadavg)"
  echo "pinned_core: $core"
} > environment.txt

for run in $(seq 1 "$kpi_runs"); do
  step "KPIs, run $run/$kpi_runs"
  taskset -c "$core" "$bench_dir/kpi_bench" > "kpis_run$run.csv" 2> /dev/null
done

# Figures, as research/experiments/024-final-figures/run_figures.sh runs them.
for run in $(seq 1 "$figure_runs"); do
  for size in "${sizes[@]}"; do
    tuples=${size%:*} repetitions=${size#*:}
    step "Figure 12, $tuples tuples, run $run/$figure_runs"
    "$bench_dir/build_throughput_bench" --tuples "$tuples" --repetitions "$repetitions" \
      > "figure12_${tuples}_run$run.csv" 2> /dev/null
  done
  step "Figures 3 and 5, run $run/$figure_runs"
  GLIBC_TUNABLES=glibc.malloc.hugetlb=1 taskset -c "$core" "$bench_dir/probe_multiplicity_bench" > "figure3_run$run.csv"
  GLIBC_TUNABLES=glibc.malloc.hugetlb=1 taskset -c "$core" "$bench_dir/probe_selectivity_bench" > "figure5_run$run.csv"
done
step "Figure 7"
taskset -c "$core" "$bench_dir/filter_false_positive_bench" > figure7_measured.csv
"$bench_dir/filter_false_positive_model_bench" > figure7_model.csv

# Counters and a profile of one KPI run, if this machine lets perf count. A virtual machine without hardware counters
# (a GitHub-hosted runner) shows "<not supported>" for the hardware events and is profiled with the software clock.
if command -v perf > /dev/null && perf stat -e task-clock -x, -o /dev/null true 2> /dev/null; then
  step "perf stat"
  perf stat -o perf_stat.txt \
    -e task-clock,cycles:u,instructions:u,branch-misses:u,cache-misses:u,L1-dcache-load-misses:u,dTLB-load-misses:u \
    -- taskset -c "$core" "$bench_dir/kpi_bench" --repetitions 1 > /dev/null 2>&1 || true
  record_event=cpu-clock
  if grep -q '^[0-9]' <<< "$(perf stat -e cycles:u -x, true 2>&1 > /dev/null)"; then
    record_event=cycles:u
  fi
  step "perf record ($record_event)"
  perf record -q -e "$record_event" -F 499 -g -o perf.data -- \
    taskset -c "$core" "$profile_bench_dir/kpi_bench" --repetitions 1 > /dev/null 2>&1 || true
  perf report -i perf.data --stdio --no-children -g none --percent-limit 0.5 --sort symbol 2> /dev/null |
    grep -v '^$' > perf_report.txt || true
  if [ -n "${FLAMEGRAPH_DIR:-}" ] && [ -x "$FLAMEGRAPH_DIR/flamegraph.pl" ]; then
    perf script -i perf.data 2> /dev/null | "$FLAMEGRAPH_DIR/stackcollapse-perf.pl" |
      "$FLAMEGRAPH_DIR/flamegraph.pl" --title "kpi_bench (one run of every KPI)" > flamegraph.svg || rm -f flamegraph.svg
  fi
  rm -f perf.data perf.data.old
else
  echo "perf is missing or may not count events here (perf_event_paranoid, or a VM without PMU)" > perf_unavailable.txt
fi
echo "load_after: $(cut -d' ' -f1-3 /proc/loadavg)" >> environment.txt
step "done: $out_dir"
