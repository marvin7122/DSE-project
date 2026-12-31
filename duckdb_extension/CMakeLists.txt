# The DuckDB extension `unchained`. DuckDB's build includes this directory through `extension_config.cmake`, so it cannot
# be built alone; see README.md.
cmake_minimum_required(VERSION 3.25)
# Optional, because the copies that are built for measurements hold only `duckdb_extension/` and `src/`.
include("${CMAKE_CURRENT_LIST_DIR}/../tools/refuse_local_build.cmake" OPTIONAL)
project(UnchainedExtension LANGUAGES CXX)

set(DSE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")
file(GLOB DSE_SOURCES CONFIGURE_DEPENDS "${DSE_SOURCE_DIR}/*.cpp")
set(EXTENSION_SOURCES src/build_team.cpp src/column_ranges.cpp src/group_conditions.cpp src/join_table.cpp src/key_packing.cpp src/key_types.cpp src/logical_dense_aggregate.cpp src/logical_right_join.cpp src/logical_unchained_join.cpp src/physical_dense_aggregate.cpp src/physical_right_join.cpp src/physical_unchained_join.cpp
                      src/row_storage.cpp
                      src/scan_filters.cpp src/tuple_values.cpp src/unchained_extension.cpp)

# DuckDB's functions use the names `<name>_extension` (static) and `<name>_loadable_extension`.
build_static_extension(unchained ${EXTENSION_SOURCES} ${DSE_SOURCES})
build_loadable_extension(unchained "" ${EXTENSION_SOURCES} ${DSE_SOURCES})
foreach(EXTENSION_TARGET unchained_extension unchained_loadable_extension)
  target_include_directories(${EXTENSION_TARGET} PRIVATE src "${DSE_SOURCE_DIR}")
  # The hash table needs C++23 and the `crc32` instruction, which x86-64-v3 contains.
  set_target_properties(${EXTENSION_TARGET} PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  target_compile_options(${EXTENSION_TARGET} PRIVATE -march=x86-64-v3)
endforeach()

install(TARGETS unchained_extension EXPORT "${DUCKDB_EXPORT_SET}" LIBRARY DESTINATION "${INSTALL_LIB_DIR}"
        ARCHIVE DESTINATION "${INSTALL_LIB_DIR}")
