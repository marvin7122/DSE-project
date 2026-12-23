# Tell DuckDB's build to compile the extension and to link it into the shell (`-DDUCKDB_EXTENSION_CONFIGS=<this file>`).
duckdb_extension_load(unchained
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}
  INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/src
  EXTENSION_VERSION 0.1
)
duckdb_extension_statically_link(unchained)
# The tests and benchmarks need the TPC-H data generator.
duckdb_extension_load(tpch)
duckdb_extension_statically_link(tpch)
