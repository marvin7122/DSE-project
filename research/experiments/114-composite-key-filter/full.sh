#!/usr/bin/env bash
# E114 d: build the three layouts, run the sanitizer comparisons, then measure TPC-H, the shapes and the peak memory.
cd ~/autoresearch/duckdb; trap "touch ~/autoresearch/duckdb/e114/DONE_full" EXIT
e114/build.sh e114/v-new e114-f1 1 || exit 1; sleep 5
for layout in 2 3; do
  e114/build.sh e114/v-new e114-f$layout $layout || exit 1; sleep 5
  e114/build.sh e112/v-base e114-base$layout $layout || exit 1; sleep 5
done
e114/checks.sh e tsan > e114/checks-final.log 2>&1
sleep 5
sed 's/e114-new1/e114-f1/g; s/instructions.csv/instructions-final.csv/' e114/instructions.sh > e114/instructions-final.sh
bash e114/instructions-final.sh > e114/instructions-final.txt
binaries="packed6 packed6-control e114-f1 e114-base2 e114-f2 e114-base3 e114-f3"
e114/measure.sh e114/tpch 4 "1 16" tpch $binaries
e114/measure.sh e114/shapes 4 "1 16" shapes $binaries
e114/memory.sh
