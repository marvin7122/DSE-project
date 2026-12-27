#!/usr/bin/env bash
# Run one A/B comparison on the benchmark server (see research/PROTOCOL.md, step 4).
#
# usage: research/run_ab.sh <experiment-dir> <baseline-bench-dir> <candidate-bench-dir> [rounds] [kpi options...]
#   <experiment-dir>       where raw runs, ab.csv and environment.txt are written
#   <*-bench-dir>          a build/release/bench directory holding kpi_bench (and ab_compare in the candidate)
#   [rounds]               A/B rounds, default 9 (experiment 019)
#
# Glue only: measurement is kpi_bench, comparison is ab_compare (both C++).
set -euo pipefail

experiment_dir=$1
baseline_bench_dir=$2
candidate_bench_dir=$3
rounds=${4:-9}
shift $(( $# >= 4 ? 4 : 3 ))
kpi_options=("$@")
core=2  # One physical core, away from core 0 (interrupt handling).

# The lock of tools/run_on_build_host.sh, held until this script ends: nothing is compiled while it measures.
mkdir -p "$HOME/autoresearch/dse-build"
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock -n 9 || { echo "run_ab: waiting for the build lock" >&2; flock 9; }

mkdir -p "$experiment_dir"
{
  echo "date: $(date --iso-8601=seconds)"
  echo "kernel: $(uname -r)"
  echo "cpu: $(lscpu | sed -n 's/^Model name: *//p')"
  echo "governor: $(cat /sys/devices/system/cpu/cpu$core/cpufreq/scaling_governor 2>/dev/null || echo unknown)"
  echo "boost: $(cat /sys/devices/system/cpu/cpufreq/boost 2>/dev/null || echo unknown)"
  echo "load_before: $(cut -d' ' -f1-3 /proc/loadavg)"
  echo "other_users: $(who | awk '{print $1}' | sort -u | grep -vxc "$(id -un)")"
  echo "pinned_core: $core"
  echo "rounds: $rounds"
  echo "kpi_options: ${kpi_options[*]:-default}"
} > "$experiment_dir/environment.txt"

: > "$experiment_dir/kpis_a.csv"
: > "$experiment_dir/kpis_b.csv"
for round in $(seq 1 "$rounds"); do
  echo "round $round/$rounds: A" >&2
  taskset -c "$core" "$baseline_bench_dir/kpi_bench" "${kpi_options[@]}" >> "$experiment_dir/kpis_a.csv"
  echo "round $round/$rounds: B" >&2
  taskset -c "$core" "$candidate_bench_dir/kpi_bench" "${kpi_options[@]}" >> "$experiment_dir/kpis_b.csv"
done
echo "load_after: $(cut -d' ' -f1-3 /proc/loadavg)" >> "$experiment_dir/environment.txt"

"$candidate_bench_dir/ab_compare" "$experiment_dir/kpis_a.csv" "$experiment_dir/kpis_b.csv" | tee "$experiment_dir/ab.csv"
