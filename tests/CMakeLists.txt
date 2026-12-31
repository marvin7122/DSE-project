# GoogleTest suite `dse_tests`.
#
# Every `tests/*_test.cpp` is compiled into one test executable; a new test file needs no change here. GoogleTest
# comes from the system installation (`find_package`), so configuring needs no network access.
find_package(GTest REQUIRED)
include(GoogleTest)

file(GLOB DSE_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")

if(DSE_TEST_SOURCES)
  add_executable(dse_tests ${DSE_TEST_SOURCES})
  target_link_libraries(dse_tests PRIVATE dse_hash dse_compile_options GTest::gtest GTest::gmock GTest::gtest_main)
  # Register every `TEST(...)` as its own CTest test, so `ctest` lists and reruns single tests.
  gtest_discover_tests(dse_tests)
endif()

# tests/query_gate_test.cpp runs the tool of the per-query gate as a process.
if(TARGET dse_tests)
  add_dependencies(dse_tests query_gate)
  target_compile_definitions(dse_tests PRIVATE DSE_QUERY_GATE_PATH="$<TARGET_FILE:query_gate>")
endif()
