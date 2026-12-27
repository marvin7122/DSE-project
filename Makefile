# Short commands for the CMake build. CMake (`CMakeLists.txt`, `CMakePresets.json`) is the build; this file only
# names the common steps.
#
# Gates:
#   make daily    fast gate, run before every push and in CI on every push:
#                 include hints, formatting check (no changes), Debug build with sanitizers, all tests
#   make weekly   thorough gate, run Sundays and before milestones:
#                 daily + clang-tidy + Release + Profile builds + ThreadSanitizer tests + coverage report
#
# Helpers:
#   make            = make daily
#   make check      alias of daily (kept for habit)
#   make release    Release build for measurements, binaries in build/release/
#   make profile    -O2 + debug info + frame pointers, binaries in build/profile/ (for perf)
#   make micro      build and run the Google Benchmark suite bench/micro/ (the cases that CodSpeed tracks in CI)
#   make tsan       ThreadSanitizer build + all tests (race detection for the parallel build)
#   make coverage   gcov-instrumented build + all tests + coverage report in build/coverage/ (needs gcovr)
#   make perf-report  quick performance report of this machine in build/perf-report/ (as the perf workflow; trends only)
#   make test       Debug build + all tests
#   make format     auto-format in place (helper, NOT part of any gate)
#   make format-check   formatting check without changes (for hooks and CI)
#   make lint       clang-tidy over src/, tests/ and bench/
#   make setup-hooks    use tools/githooks/ as the repo's hooks (pre-commit, pre-push)
#   make clean      delete build/
#
# With `git config dse.buildHost <ssh destination>`, every target that compiles, tests, lints or measures runs on that
# machine instead (tools/run_on_build_host.sh); format, format-check and check-includes stay local.
CPP_FILES := $(wildcard src/*.cpp src/*.h tests/*.cpp tests/*.h bench/*.cpp bench/*.h bench/micro/*.cpp)
# clang-tidy reads the Debug build, which lacks bench/micro/ (it needs Google Benchmark), so lint skips it.
LINT_FILES := $(filter-out bench/micro/%,$(filter %.cpp,$(CPP_FILES)))

override BUILD_HOST := $(shell git config --get dse.buildHost 2>/dev/null)
REMOTE_TARGETS := daily weekly debug release profile perf-report micro tsan coverage test lint
# The test targets run this many tests at the same time: one per physical core, because several tests start threads of
# their own.
TEST_JOBS := $(or $(filter-out 0,$(shell lscpu -p=core,socket 2>/dev/null | grep '^[0-9]' | sort -u | wc -l)),1)

all: daily

# Kept for habit: the old `make check` auto-formatted in place, so it could never run in CI.
# It is now this alias; use `make format` when files really need reformatting.
check: daily

ifneq ($(BUILD_HOST),)
$(REMOTE_TARGETS):
	@tools/run_on_build_host.sh make $@
else
daily: check-includes format-check test
	@echo "daily passed: includes, format-check, debug build, tests"

weekly: daily lint release profile tsan coverage
	@echo "weekly passed: daily, lint, release build, profile build, tsan tests, coverage"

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

perf-report: release profile
	PROFILE_BENCH_DIR=build/profile/bench tools/perf/run_perf_report.sh build/release/bench build/perf-report --quick
	python3 tools/perf/plot_figures.py build/perf-report

micro:
	cmake --preset micro
	cmake --build --preset micro --target dse_micro_bench
	build/micro/bench/micro/dse_micro_bench

tsan:
	cmake --preset tsan
	cmake --build --preset tsan
	ctest --preset tsan -j $(TEST_JOBS)

# The gcovr flag below works around a known gcov bug (GCC 68080: negative hit counts for some lambdas).
# Line-coverage floor: the first measured baseline (2026-12-21) was 74.5 % over src/; the floor is 70 %
# so that weekly fails on a real regression, and it is raised whenever coverage improves durably.
coverage:
	cmake --preset coverage
	cmake --build --preset coverage
	ctest --preset coverage -j $(TEST_JOBS)
	@command -v gcovr >/dev/null 2>&1 || { echo "gcovr not found: install it with 'pipx install gcovr' (CI does this)"; exit 1; }
	gcovr --root . build/coverage --filter 'src/.*' --print-summary --fail-under-line 70 \
	  --gcov-ignore-parse-errors=negative_hits.warn_once_per_file \
	  --html-details build/coverage/coverage.html --xml build/coverage/coverage.xml
	@echo "coverage report: build/coverage/coverage.html"

test: debug
	@if [ -f build/debug/tests/dse_tests ]; then ctest --preset debug -j $(TEST_JOBS); \
	  else echo "no tests/*_test.cpp yet"; fi

lint: debug
	@if [ -n "$(LINT_FILES)" ]; then \
	  if command -v run-clang-tidy >/dev/null 2>&1; then \
	    run-clang-tidy -p build/debug -quiet -j "$$(nproc)" $(LINT_FILES); \
	  else \
	    clang-tidy -p build/debug --quiet $(LINT_FILES); \
	  fi; \
	fi
endif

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
	@awk 'length > 120 {print FILENAME ":" FNR ": line is " length " columns, over the 120-column limit"; bad=1} END {exit bad}' $(CPP_FILES)

clean:
	rm -rf build

setup-hooks:
	git config core.hooksPath tools/githooks
	@echo "hooks active: tools/githooks (pre-commit: format + clang-tidy on staged C++, pre-push: daily)"

.PHONY: all check daily weekly debug release profile micro perf-report tsan coverage test check-includes format format-check lint setup-hooks clean
