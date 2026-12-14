#!/usr/bin/env bash
# Run one experiment on the benchmark server (see research/PROTOCOL.md, steps 3 to 5).
#
# usage: research/run_experiment.sh <candidate-source-dir> <reference-source-dir> <result-dir> [rounds]
#   <candidate-source-dir>  source tree of the candidate (synced from the experiment worktree)
#   <reference-source-dir>  source tree of the last kept state, already built in Release
#   <result-dir>            where the experiment artifacts go
#
# Steps: correctness gate (Debug build with ASan/UBSan, all tests), Release build, interleaved A/B measurement.
# The script stops at the first failing step, so a candidate that fails the gate is never measured.
set -euo pipefail

candidate_dir=$1
reference_dir=$2
result_dir=$3
rounds=${4:-9}
mkdir -p "$result_dir"

echo "== correctness gate (Debug, sanitizers, tests)" >&2
(cd "$candidate_dir" && cmake --preset debug > /dev/null && cmake --build --preset debug -j 32 2>&1 | grep -E "error|warning" || true)
(cd "$candidate_dir" && ctest --preset debug -j 16 2>&1 | tail -3) | tee "$result_dir/tests.txt"
grep -q "100% tests passed" "$result_dir/tests.txt"

echo "== release build" >&2
(cd "$candidate_dir" && cmake --preset release > /dev/null && cmake --build --preset release -j 32 2>&1 | grep -E "error|warning" || true)
test -x "$candidate_dir/build/release/bench/kpi_bench"

echo "== A/B measurement" >&2
# Bind the artifact to the measured code: fingerprints of both source trees and hashes of both binaries.
{
  echo "candidate_fingerprint: $("$candidate_dir/research/fingerprint.sh" --dir "$candidate_dir")"
  echo "reference_fingerprint: $("$candidate_dir/research/fingerprint.sh" --dir "$reference_dir")"
  echo "candidate_kpi_bench_sha256: $(sha256sum "$candidate_dir/build/release/bench/kpi_bench" | cut -d' ' -f1)"
  echo "reference_kpi_bench_sha256: $(sha256sum "$reference_dir/build/release/bench/kpi_bench" | cut -d' ' -f1)"
} > "$result_dir/fingerprints.txt"
"$candidate_dir/research/run_ab.sh" "$result_dir" "$reference_dir/build/release/bench" \
  "$candidate_dir/build/release/bench" "$rounds"
