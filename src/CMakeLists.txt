# Library `dse_hash`: the hash tables and their building blocks.
#
# Every `src/*.cpp` is compiled into the library, so a new module needs no change here: add `src/<module>.h` and
# `src/<module>.cpp`, then re-run the build. Headers are included as `#include "<module>.h"`.
# `CONFIGURE_DEPENDS` makes the build notice new or deleted files without a manual re-configure.
file(GLOB DSE_HASH_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

if(DSE_HASH_SOURCES)
  add_library(dse_hash STATIC ${DSE_HASH_SOURCES})
  target_include_directories(dse_hash PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(dse_hash PRIVATE dse_compile_options)
else()
  # Until the first `.cpp` exists, the library consists of headers only.
  add_library(dse_hash INTERFACE)
  target_include_directories(dse_hash INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
