#!/usr/bin/env bash
# E129: build e129/v-<name> into e129/<name> (count) or bin/e129-<name>; one hold of the build lock per build.
# Usage: build.sh <name> <output file>
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e129; name=$1; out=$2
trap 'touch $e/DONE_build_$name' EXIT
[ ! -e "$out" ] || { echo "STOP: $out exists"; exit 1; }
options=(-G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 -DCMAKE_BUILD_TYPE=Release)
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
rm -rf $e/project; mkdir -p $e/project; cp -r $e/v-$name/src $e/v-$name/duckdb_extension $e/project/
find $e/project -type f -exec touch {} +
timeout -k 30 3600 cmake -S $d/src "${options[@]}" -B $e/build-release -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake > $e/build-$name.log 2>&1 9>&- &&
  timeout -k 30 3600 cmake --build $e/build-release -j 30 >> $e/build-$name.log 2>&1 9>&- || { grep -E "error" $e/build-$name.log | head -20; echo "BUILD FAILED $name"; exit 1; }
cp $e/build-release/duckdb "$out"; echo "built $name $(sha256sum "$out" | cut -c1-16)"
