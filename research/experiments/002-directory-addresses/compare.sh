#!/usr/bin/env bash
# Measure one benchmark at two commits on the same machine and store the raw results next to the experiment.
#
# usage: compare.sh <experiment directory> <baseline commit> <candidate commit> <benchmark> [options...]
#
# Both commits are built from clean checkouts, so uncommitted changes cannot leak into a result. The runs alternate
# (baseline, candidate, baseline, ...), so that a slow drift of clock frequency or temperature affects both sides.
# All runs are pinned to one CPU. Environment variables: ROUNDS (default 5), CPU (default 2).
set -euo pipefail

if [ "$#" -lt 4 ]; then
  sed -n '4p' "$0" >&2
  exit 2
fi
repository="$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
experiment="$(realpath -m "$1")"
declare -A commits=([baseline]="$(git rev-parse --verify "$2^{commit}")" [candidate]="$(git rev-parse --verify "$3^{commit}")")
benchmark="$4"
shift 4
rounds="${ROUNDS:-5}"
cpu="${CPU:-2}"

checkouts="$(mktemp -d)"
cleanup() {
  for variant in baseline candidate; do
    git -C "$repository" worktree remove --force "$checkouts/$variant" 2>/dev/null || true
  done
  rm -rf "$checkouts"
}
trap cleanup EXIT

for variant in baseline candidate; do
  git -C "$repository" worktree add --quiet --detach "$checkouts/$variant" "${commits[$variant]}"
  (cd "$checkouts/$variant" && cmake --preset release && cmake --build --preset release --target "$benchmark") \
    > "$checkouts/$variant.log" 2>&1 || { cat "$checkouts/$variant.log" >&2; exit 1; }
done

mkdir -p "$experiment"
{
  echo "date:       $(date --iso-8601=seconds)"
  echo "command:    $benchmark $*"
  echo "rounds:     $rounds, alternating, pinned to CPU $cpu"
  # The tree of `src/` identifies the measured code even after the commit message is amended.
  for variant in baseline candidate; do
    echo "$variant: src tree $(git rev-parse "${commits[$variant]}:src")"
  done
  echo "cpu:        $(lscpu | sed -n 's/^Model name: *//p')"
  echo "caches:     $(lscpu | grep -E '^L[123]' | tr -s ' ' | paste -sd ';')"
  echo "governor:   $(cat "/sys/devices/system/cpu/cpu$cpu/cpufreq/scaling_governor" 2>/dev/null || echo unknown)"
  echo "huge pages: $(cat /sys/kernel/mm/transparent_hugepage/enabled 2>/dev/null || echo unknown)"
  echo "kernel:     $(uname -r)"
  echo "compiler:   $(c++ --version | head -1)"
} > "$experiment/environment-$benchmark.txt"

results="$experiment/$benchmark.csv"
for round in $(seq 1 "$rounds"); do
  for variant in baseline candidate; do
    taskset -c "$cpu" "$checkouts/$variant/build/release/bench/$benchmark" "$@" > "$checkouts/run.csv"
    if [ "$round" = 1 ] && [ "$variant" = baseline ]; then
      sed -n '1s/^/variant,round,/p' "$checkouts/run.csv" > "$results"
    fi
    sed -n "2,\$s/^/$variant,$round,/p" "$checkouts/run.csv" >> "$results"
  done
done
echo "wrote $results"
