#!/usr/bin/env bash
# E128: a DuckDB with the tpcds extension (own build folder), TPC-DS SF 10 in e128/tpcds.duckdb and the 99 query texts
# in e128/queries.tsv. One hold of the build lock for the build and one for the data.
set -euo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e128
trap 'touch $e/DONE_data' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
options=(-G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0
  -DENABLE_EXTENSION_AUTOINSTALL=0)
printf 'duckdb_extension_load(tpcds)\nduckdb_extension_statically_link(tpcds)\n' > $e/tpcds_config.cmake
flock 9
timeout -k 30 3600 cmake -S $d/src "${options[@]}" -B $e/build-gen -DCMAKE_BUILD_TYPE=Release \
  -DDUCKDB_EXTENSION_CONFIGS=$e/tpcds_config.cmake > $e/build-gen.log 2>&1 9>&-
timeout -k 30 3600 cmake --build $e/build-gen -j 30 >> $e/build-gen.log 2>&1 9>&-
flock -u 9; sleep 5
flock 9
timeout -k 30 3600 $e/build-gen/duckdb $e/tpcds.duckdb -c "CALL dsdgen(sf = 10)" > $e/dsdgen.log 2>&1 9>&-
flock -u 9; sleep 5
$e/build-gen/duckdb -json -c "SELECT query_nr, query FROM tpcds_queries() ORDER BY query_nr" > $e/queries.json
python3 -I $e/queries.py $e/queries.json $e/tpcds.duckdb > $e/queries.tsv
rm -rf $e/build-gen
echo "data done: $(wc -l < $e/queries.tsv) queries, $(du -h $e/tpcds.duckdb | cut -f1)"
