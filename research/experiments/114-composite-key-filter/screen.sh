#!/usr/bin/env bash
# E114 b and c: build layout 1, count instructions, then 3 rounds of TPC-H.
cd ~/autoresearch/duckdb; trap "touch ~/autoresearch/duckdb/e114/DONE_screen" EXIT
e114/build.sh e114/v-new e114-new1 1 || exit 1; sleep 5
e114/instructions.sh > e114/instructions.txt
e114/measure.sh e114/screen 3 "1 16" tpch packed6 packed6-control e114-new1
