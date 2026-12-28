#!/usr/bin/env bash
# E109: build bin/<name> from e109/v-<variant> under the build lock. Usage: build.sh <variant> <name>
set -euo pipefail
cd ~/autoresearch/duckdb
[ ! -e bin/$2 ] || { echo "error: bin/$2 exists"; exit 1; }
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
rm -rf project/src project/duckdb_extension; cp -r e109/v-$1/src e109/v-$1/duckdb_extension project/
find project/src project/duckdb_extension -type f -exec touch {} +
./build_ext.sh; grep -q "^rc 0 " build_ext.log || { echo "BUILD FAILED $2"; grep -E "error" build_ext.log | head; exit 1; }
cp build-release/duckdb bin/$2; echo "$2 $(sha256sum bin/$2 | cut -c1-16) $(date +%T)"
