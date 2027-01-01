# Sourced by the scripts of E127, on the server. Own source copy and own build folders in e127/.
cd ~/autoresearch/duckdb
source e108/common.sh
e=$HOME/autoresearch/duckdb/e127
d=$HOME/autoresearch/duckdb
options=(-G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0)
release=(-DCMAKE_BUILD_TYPE=Release)
asan=(-DCMAKE_BUILD_TYPE=RelWithDebInfo -DFORCE_ASSERT=1 -DENABLE_SANITIZER=1 -DENABLE_UBSAN=1 -DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1)
tsan=(-DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_THREAD_SANITIZER=1 -DENABLE_SANITIZER=0 -DENABLE_UBSAN=0 "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O1 -g1" -DENABLE_JEMALLOC=OFF)
runner=() # ThreadSanitizer's build and runs need a fixed address layout: `setarch -R`.
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
lock() { flock 9; }
unlock() { flock -u 9; sleep 5; }

copy_project() { # <purpose>
  rm -rf $e/project-$1; mkdir -p $e/project-$1; cp -r $e/source/src $e/source/duckdb_extension $e/project-$1/
  find $e/project-$1 -type f -exec touch {} +
}

build_in() { # <purpose> <log name> <cmake option>...
  local purpose=$1 log=$2; shift 2
  "${runner[@]}" cmake -S $d/src "${options[@]}" -B $e/build-$purpose \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project-$purpose/duckdb_extension/extension_config.cmake "$@" > $e/build-$log.log 2>&1 &&
    "${runner[@]}" cmake --build $e/build-$purpose -j 30 >> $e/build-$log.log 2>&1 ||
    { grep -m5 error $e/build-$log.log; echo "BUILD FAILED $log"; exit 1; }
}

compare() { # <shell> <project> <output>
  local work
  work=$(mktemp -d /tmp/e127-compare-XXXX)
  JOBS=8 "${runner[@]}" $e/$2/duckdb_extension/test/compare_joins.sh $1 $work > $3 2>&1
  rm -rf $work
}

summary() { # <label> <output>
  echo "$1: $(grep failures $2), $(grep -c ^ok $2) ok, sanitizer lines $(grep -cE 'runtime error:|Sanitizer' $2)"
  grep ^FAILED $2 | head -12 | cut -c1-200
}
