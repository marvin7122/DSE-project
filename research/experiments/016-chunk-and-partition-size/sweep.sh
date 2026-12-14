#!/bin/bash
# Build one variant of the tree per constant and run the variants alternately. Argument: the source tree.
# Output: CSV rows `constant,kibibytes,metric,value` on standard output.
set -euo pipefail
source_dir=$1
work_dir=$(mktemp -d -p "$(dirname "$source_dir")" sweep.XXXX)
trap 'rm -rf "$work_dir"' EXIT
variants=(chunk:1 chunk:2 chunk:4 chunk:8 chunk:16 partition:32 partition:64 partition:256 partition:512)
for variant in "${variants[@]}"; do
  kind=${variant%:*} kibibytes=${variant#*:} tree=$work_dir/$variant
  mkdir "$tree"
  (cd "$source_dir" && tar -cf - --exclude=build .) | tar -xf - -C "$tree"
  if [ "$kind" = chunk ]; then
    sed -i -E "s/(kSmallChunkBytes = )4096;/\1$((kibibytes * 1024));/; s/(kSmallChunksPerLargeChunk = )512;/\1$((2048 / kibibytes));/" "$tree/src/partitioned_build_side.h"
    grep -q "kSmallChunkBytes = $((kibibytes * 1024));" "$tree/src/partitioned_build_side.h"
    grep -q "kSmallChunksPerLargeChunk = $((2048 / kibibytes));" "$tree/src/partitioned_build_side.h"
  else
    sed -i -E "s/(kLargestPartitionByteCount = ).*;/\1std::size_t{$((kibibytes * 1024))};/" "$tree/src/unchained_hash_table.cpp"
    grep -q "kLargestPartitionByteCount = std::size_t{$((kibibytes * 1024))};" "$tree/src/unchained_hash_table.cpp"
  fi
  (cd "$tree" && cmake --preset release > /dev/null && cmake --build --preset release -j 16 --target kpi_bench > build.log 2>&1) || { grep error "$tree/build.log" >&2; exit 1; }
done
echo "constant,kibibytes,metric,value"
for _ in 1 2 3 4 5; do
  for variant in "${variants[@]}"; do
    taskset -c 2 "$work_dir/$variant/build/release/bench/kpi_bench" | sed "s/^/${variant/:/,},/"
  done
done
