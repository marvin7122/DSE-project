#!/usr/bin/env bash
# E111: build e111/v-<name> as bin/e111-<name>. The caller holds the build lock.
set -u; cd ~/autoresearch/duckdb; name=$1; e=$PWD/e111; [ ! -e bin/e111-$name ] || { echo "error: bin/e111-$name exists"; exit 1; }
rm -rf $e/project; mkdir -p $e/project; cp -r $e/v-$name/src $e/v-$name/duckdb_extension $e/project/
find $e/project -type f -exec touch {} +
cmake -S src -B $e/build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 > $e/build-$name.log 2>&1 && cmake --build $e/build-release -j 30 >> $e/build-$name.log 2>&1 || { grep -E "error" $e/build-$name.log | head; echo "BUILD FAILED $name"; exit 1; }
cp $e/build-release/duckdb bin/e111-$name; echo "built e111-$name $(date +%T)"; sha256sum bin/e111-$name | cut -c1-16
