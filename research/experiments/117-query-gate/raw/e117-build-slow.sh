#!/usr/bin/env bash
# Runs on the server: build bin/e117-slow, the main source with a probe that E117_SPINS slows, under the build lock.
set -euo pipefail
cd ~/autoresearch/duckdb
e=$PWD/e117
[ ! -e $e/bin/e117-slow ] || { echo "error: $e/bin/e117-slow exists" >&2; exit 1; }
mkdir -p $e/project
cp -r e115/v-base/src e115/v-base/duckdb_extension $e/project/
cp $e/slow_join.cpp $e/project/duckdb_extension/src/physical_unchained_join.cpp
find $e/project -type f -exec touch {} +
(
  flock 9
  echo "build starts $(date +%T)"
  cmake -S src -B $e/build-release -G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DBUILD_UNITTESTS=OFF \
    -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 -DCMAKE_BUILD_TYPE=Release \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake > $e/build-slow.log 2>&1
  cmake --build $e/build-release -j 30 >> $e/build-slow.log 2>&1
  cp $e/build-release/duckdb $e/bin/e117-slow
  echo "build ends $(date +%T)"
) 9>> $HOME/autoresearch/dse-build/build.lock
rm -rf $e/build-release
ls -la $e/bin/e117-slow
