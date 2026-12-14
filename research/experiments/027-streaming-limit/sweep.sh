#!/bin/bash
# Build one variant of the tree per limit and run the variants alternately. Argument: the source tree.
# Output: CSV rows `mebibytes,metric,value` on standard output.
set -euo pipefail
source_dir=$1
work_dir=$(mktemp -d -p "$(dirname "$source_dir")" sweep.XXXX)
trap 'rm -rf "$work_dir"' EXIT
limits=(8 16 24 32 64)
for limit in "${limits[@]}"; do
  tree=$work_dir/$limit
  mkdir "$tree"
  (cd "$source_dir" && tar -cf - --exclude=build .) | tar -xf - -C "$tree"
  sed -i -E "s/(kLevel3CacheBytes = std::size_t\{)32(\} << 20U;)/\1$limit\2/" "$tree/src/partitioned_build_side.cpp"
  grep -q "kLevel3CacheBytes = std::size_t{$limit} << 20U;" "$tree/src/partitioned_build_side.cpp"
  (cd "$tree" && cmake --preset release > /dev/null && cmake --build --preset release -j 16 --target kpi_bench > build.log 2>&1) || { grep error "$tree/build.log" >&2; exit 1; }
done
echo "mebibytes,metric,value"
for _ in 1 2 3 4 5; do
  for limit in "${limits[@]}"; do
    taskset -c 2 "$work_dir/$limit/build/release/bench/kpi_bench" | sed "s/^/$limit,/"
  done
done
