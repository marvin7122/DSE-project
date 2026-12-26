#!/usr/bin/env bash
# E082: profile-guided optimization of the extension's own code. Waits for E081.
cd ~/autoresearch/duckdb; rm -f DONE_E082B; trap "touch ~/autoresearch/duckdb/DONE_E082B" EXIT
until [ -e DONE_E083 ]; do sleep 2; done
# The copy project-e082 has the option already.
: 's/PRIVATE -march=x86-64-v3)/PRIVATE -march=x86-64-v3 ${UNCHAINED_OPTIONS})/' project-e082/duckdb_extension/CMakeLists.txt
grep -c UNCHAINED_OPTIONS project-e082/duckdb_extension/CMakeLists.txt
counts=$PWD/pgo-counts-$(date +%s); mkdir -p $counts
build() { # build <compile options> <binary>
  cmake -S src -B build-pgo -G Ninja -DCMAKE_BUILD_TYPE=Release -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DDUCKDB_EXTENSION_CONFIGS=$PWD/project-e082/duckdb_extension/extension_config.cmake -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 -DCMAKE_CXX_STANDARD_LIBRARIES=-lgcov -DCMAKE_EXE_LINKER_FLAGS= -DCMAKE_SHARED_LINKER_FLAGS= -DCMAKE_MODULE_LINKER_FLAGS= "-DUNCHAINED_OPTIONS=$1" > build_pgo_$2.log 2>&1 && cmake --build build-pgo -j 30 >> build_pgo_$2.log 2>&1 || { echo "build $2 failed"; grep -m5 -E "error|undefined" build_pgo_$2.log | cut -c1-250; exit 1; }
  echo "build $2 finished $(date +%T)"; cp build-pgo/duckdb bin/$2; }
build "-fprofile-generate=$counts;-fprofile-update=atomic" train
for q in $(seq 1 22); do s=$(bin/dense -readonly -noheader -list db/sf1.duckdb -c "SELECT query FROM tpch_queries() WHERE query_nr = $q"); bin/train -readonly db/sf1.duckdb -c "SET threads = 16; ${s%;}" > /dev/null || echo "training $q failed"; done
[ -n "$(find $counts -name '*.gcda' | head -1)" ] || { echo "no counts were recorded"; exit 1; }
echo "count files: $(find $counts -name '*.gcda' | wc -l)"
build "-fprofile-use=$counts;-fprofile-correction;-Wno-missing-profile" pgo
grep -c "profile count data file not found" build_pgo_pgo.log
w=$(mktemp -d /tmp/unchained-pgo-XXXX); project-e082/duckdb_extension/test/compare_joins.sh $PWD/bin/pgo $w > $w/log 2>&1; grep -E "FAILED|failures" $w/log | cut -c1-250; grep -q "^0 failures" $w/log || exit 1
./shapes.sh e082b 2 1 dense pgo
./measure.sh e082b dense pgo
