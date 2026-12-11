# Benchmark programs.
#
# Every `bench/<name>.cpp` becomes its own executable `<name>`, because each benchmark reproduces one experiment
# (one figure of the paper) and is run and profiled on its own. A new benchmark needs no change here.
file(GLOB DSE_BENCH_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

foreach(benchmark_source IN LISTS DSE_BENCH_SOURCES)
  get_filename_component(benchmark_name "${benchmark_source}" NAME_WE)
  add_executable(${benchmark_name} "${benchmark_source}")
  target_link_libraries(${benchmark_name} PRIVATE dse_hash dse_compile_options)
endforeach()
