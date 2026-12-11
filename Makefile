# Short commands for the CMake build. CMake (`CMakeLists.txt`, `CMakePresets.json`) is the build; this file only
# names the common steps.
#
#   make            = make check: include hints, auto-format, Debug build with sanitizers, all tests
#   make release    Release build for measurements, binaries in build/release/
#   make profile    -O2 + debug info + frame pointers, binaries in build/profile/ (for perf)
#   make test       Debug build + all tests
#   make format-check   formatting check without changes (for hooks and CI)
#   make lint       clang-tidy over src/, tests/ and bench/
#   make clean      delete build/
CPP_FILES := $(wildcard src/*.cpp src/*.h tests/*.cpp tests/*.h bench/*.cpp bench/*.h)

all: check

check: check-includes format test
	@echo "check passed: includes, format, debug build, tests"

debug:
	cmake --preset debug
	cmake --build --preset debug
	@# clangd and the pre-commit gate look for build/compile_commands.json.
	ln -sf debug/compile_commands.json build/compile_commands.json

release:
	cmake --preset release
	cmake --build --preset release

profile:
	cmake --preset profile
	cmake --build --preset profile

test: debug
	@if [ -f build/debug/tests/dse_tests ]; then ctest --preset debug; else echo "no tests/*_test.cpp yet"; fi

check-includes:
	@bad=0; \
	for f in $(CPP_FILES); do \
	  if grep -q '#include <unique_ptr>' "$$f"; then echo "$$f: replace #include <unique_ptr> with #include <memory>"; bad=1; fi; \
	  if grep -q '#include <bits/stdc++.h>' "$$f"; then echo "$$f: replace #include <bits/stdc++.h> with the specific standard headers you use"; bad=1; fi; \
	done; \
	test "$$bad" -eq 0

format:
	@if [ -n "$(CPP_FILES)" ]; then clang-format -i $(CPP_FILES); fi

format-check:
	@if [ -n "$(CPP_FILES)" ]; then clang-format --dry-run --Werror $(CPP_FILES); fi

lint: debug
	@if [ -n "$(filter %.cpp,$(CPP_FILES))" ]; then clang-tidy -p build/debug $(filter %.cpp,$(CPP_FILES)); fi

clean:
	rm -rf build

.PHONY: all check debug release profile test check-includes format format-check lint clean
