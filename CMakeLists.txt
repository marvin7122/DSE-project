# Build for the unchained hash table project (Birler et al., DaMoN 2024).
#
# Layout:
#   src/    library `dse_hash`: the hash tables and their building blocks (every `src/*.cpp` is compiled in)
#   tests/  GoogleTest suite `dse_tests`: every `tests/*_test.cpp` is one part of the suite
#   bench/  benchmark programs: every `bench/*.cpp` becomes its own executable
#   bench/micro/  Google Benchmark suite for CodSpeed, only with `-DDSE_MICRO_BENCH=ON` (downloads Google Benchmark)
#
# Build types (see `CMakePresets.json` and the `Makefile` targets):
#   Debug           -O0, AddressSanitizer + UndefinedBehaviorSanitizer, assertions on: for tests
#   Release         -O3, assertions off: for measurements
#   RelWithDebInfo  -O2 with debug info and frame pointers: for `perf record --call-graph` and flame graphs
cmake_minimum_required(VERSION 3.28)
# Before `project()`, which already compiles test programs.
include("${CMAKE_CURRENT_SOURCE_DIR}/tools/refuse_local_build.cmake")
project(dse_unchained_hash LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# The project uses no C++20 modules. Without the scan, `compile_commands.json` stays free of GCC-only module flags that
# clang-tidy rejects.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
# Write `compile_commands.json` for clangd and clang-tidy.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# The paper's hash function uses the `crc32` instruction (SSE4.2), so every build targets at least that ISA level.
# `-march=native` additionally tunes for the machine that compiles: build on the machine you measure on.
option(DSE_NATIVE "Compile with -march=native (otherwise only -msse4.2)" ON)
# The Google Benchmark suite downloads Google Benchmark when CMake configures, so it is off unless asked for: the gates
# configure without network access.
option(DSE_MICRO_BENCH "Build the Google Benchmark suite bench/micro (downloads Google Benchmark)" OFF)
# The sanitizers of the Debug build, as one `-fsanitize=` list. The default (ASan + UBSan) cannot be combined with
# ThreadSanitizer or with gcov coverage, so the `tsan` and `coverage` presets override this instead of adding rules.
set(DSE_SANITIZERS "address,undefined" CACHE STRING "Sanitizers of the Debug build (empty for none)")
# gcov instrumentation for the `coverage` preset; `make coverage` turns the counters into a report.
option(DSE_COVERAGE "Instrument for gcov coverage (only with the coverage preset)" OFF)

# Collects the compile options of the project's own targets. Third-party code (GoogleTest) does not link this target,
# so its headers stay free of the strict warnings.
add_library(dse_compile_options INTERFACE)
target_compile_options(dse_compile_options INTERFACE
  -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wnull-dereference -Wold-style-cast
  -Woverloaded-virtual -Wnon-virtual-dtor -Weffc++ -Werror
  # The static analyzer is slow and only finds bugs, so only the Debug build runs it. GCC 14 (the benchmark server)
  # reports a false leak inside the libstdc++ hash containers (`_Hash_node_base` allocation), so the analyzer runs
  # only from GCC 16 on, the version on which the code was verified clean.
  $<$<AND:$<CONFIG:Debug>,$<CXX_COMPILER_ID:GNU>,$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,16>>:-fanalyzer>
  $<IF:$<BOOL:${DSE_NATIVE}>,-march=native,-msse4.2>
  # Frame pointers let `perf` reconstruct call stacks cheaply.
  $<$<CONFIG:Debug,RelWithDebInfo>:-fno-omit-frame-pointer>)
if(DSE_SANITIZERS)
  target_compile_options(dse_compile_options INTERFACE $<$<CONFIG:Debug>:-fsanitize=${DSE_SANITIZERS}>)
  target_link_options(dse_compile_options INTERFACE $<$<CONFIG:Debug>:-fsanitize=${DSE_SANITIZERS}>)
endif()
if(DSE_COVERAGE)
  target_compile_options(dse_compile_options INTERFACE --coverage)
  target_link_options(dse_compile_options INTERFACE --coverage)
endif()

# A sanitizer whose runtime library is not installed only fails when the first executable links, with a raw
# linker error. Probe the link now so that the failure names the missing package instead.
if(DSE_SANITIZERS AND CMAKE_BUILD_TYPE STREQUAL "Debug")
  include(CheckCXXSourceCompiles)
  unset(DSE_SANITIZER_LINKS CACHE)
  set(CMAKE_REQUIRED_FLAGS "-fsanitize=${DSE_SANITIZERS}")
  set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=${DSE_SANITIZERS}")
  check_cxx_source_compiles("int main() { return 0; }" DSE_SANITIZER_LINKS)
  if(NOT DSE_SANITIZER_LINKS)
    message(FATAL_ERROR
      "Linking with -fsanitize=${DSE_SANITIZERS} failed: the sanitizer runtime is not installed "
      "(Fedora: 'sudo dnf install libtsan libasan libubsan'; Debian/Ubuntu: 'sudo apt-get install libtsan2').")
  endif()
endif()

add_subdirectory(src)
add_subdirectory(bench)
if(DSE_MICRO_BENCH)
  add_subdirectory(bench/micro)
endif()

enable_testing()
add_subdirectory(tests)
