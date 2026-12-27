#!/usr/bin/env bash
# E106: build bin/e106-count from e106/v-count (throwaway) under the build lock. Waits until the builds of E104 are done.
set -euo pipefail
cd ~/autoresearch/duckdb; trap "touch ~/autoresearch/duckdb/e106/DONE_build" EXIT
while [ ! -e e104/DONE_build ]; do sleep 20; done
[ ! -e bin/e106-count ] || { echo "error: bin/e106-count exists"; exit 1; }
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
rm -rf project/src project/duckdb_extension; cp -r e106/v-count/src e106/v-count/duckdb_extension project/
find project/src project/duckdb_extension -type f -exec touch {} +
./build_ext.sh; grep -q "^rc 0 " build_ext.log || { echo "BUILD FAILED"; grep -E "error" build_ext.log | head; exit 1; }
cp build-release/duckdb bin/e106-count; echo "e106-count $(sha256sum bin/e106-count | cut -c1-16) $(date +%T)"
