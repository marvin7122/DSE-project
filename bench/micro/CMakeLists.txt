# Google Benchmark suite `dse_micro_bench` (`micro_bench.cpp`, `extension_bench.cpp`), for local runs and for CodSpeed's
# continuous performance tracking (`.github/workflows/codspeed.yml`). Only configured with `-DDSE_MICRO_BENCH=ON` (preset `micro`),
# because it downloads Google Benchmark, and the gates must configure without network access.
#
# Google Benchmark comes from CodSpeed's compatibility layer (codspeed-cpp, MIT license). While `CODSPEED_MODE` is
# `off`, the default, it is plain Google Benchmark; `-DCODSPEED_MODE=simulation` adds the hooks of the CodSpeed runner:
#   cmake --preset micro                               local run with wall-clock times (`make micro`)
#   cmake --preset micro -DCODSPEED_MODE=simulation    what CI runs under `CodSpeedHQ/action`
include(FetchContent)

set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "Do not build the tests of Google Benchmark." FORCE)
set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "Do not build the GoogleTest tests of Google Benchmark." FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "Do not install Google Benchmark." FORCE)

# `SYSTEM` keeps the strict warnings of this project out of the third-party headers.
FetchContent_Declare(google_benchmark
  GIT_REPOSITORY https://github.com/CodSpeedHQ/codspeed-cpp.git
  GIT_TAG v3.0.1
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR google_benchmark
  SYSTEM)
FetchContent_MakeAvailable(google_benchmark)

add_executable(dse_micro_bench micro_bench.cpp extension_bench.cpp)
target_link_libraries(dse_micro_bench PRIVATE dse_hash dse_compile_options benchmark::benchmark)
