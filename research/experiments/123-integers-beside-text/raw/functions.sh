# Sourced by the scripts of E123, on the server in the directory above e123/. `e123/v-<name>` hold `src` and
# `duckdb_extension` of one source; the build takes its own copy of them, `e123/project-release`.
source e108/common.sh
e=$PWD/e123
options=(-G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0)

build() { # <name>: build e123/v-<name> as bin/e123-<name>, holding the lock.
  [ ! -e bin/e123-$1 ] || { echo "error: bin/e123-$1 exists"; return 1; }
  (
    flock 9
    echo "build $1 starts $(date +%T)"
    rm -rf $e/project-release; mkdir -p $e/project-release; cp -r $e/v-$1/src $e/v-$1/duckdb_extension $e/project-release/
    find $e/project-release -type f -exec touch {} +
    cmake -S src -B $e/build-release "${options[@]}" -DCMAKE_BUILD_TYPE=Release -DDUCKDB_EXTENSION_CONFIGS=$e/project-release/duckdb_extension/extension_config.cmake > $e/build-$1.log 2>&1 &&
      cmake --build $e/build-release -j 30 >> $e/build-$1.log 2>&1 || { grep -E "error" $e/build-$1.log | head; echo "BUILD FAILED $1"; exit 1; }
    cp $e/build-release/duckdb bin/e123-$1; echo "built e123-$1 $(sha256sum bin/e123-$1 | cut -c1-16) $(date +%T)"
  ) 9>> "$HOME/autoresearch/dse-build/build.lock" || return 1
  sleep 5
}
