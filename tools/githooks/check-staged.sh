#!/bin/sh
# The checks of the commit gate for the staged paths given as arguments, in the tree of the current directory: the
# working tree, or on the build machine a copy of the index (tools/run_on_build_host.sh --index).
set -eu

make format-check check-includes

# The staged paths, one per line. File names in this repository contain no spaces.
[ $# -gt 0 ] || exit 0
staged_paths=$(printf '%s\n' "$@")

staged_headers=$(printf '%s\n' "$staged_paths" | grep -E '\.h$' || true)
staged_build_files=$(printf '%s\n' "$staged_paths" | grep -E '(^|/)CMakeLists\.txt$|^CMakePresets\.json$|^\.clang-tidy$' || true)
# `bench/micro/` has no entry in the Debug compile database (it needs Google Benchmark), so `make lint`
# excludes it too; the format check above still covers it.
staged_sources=$(printf '%s\n' "$staged_paths" | grep -E '\.cpp$' | grep -v -E '^(bench/micro|duckdb_extension)/' || true)
# The extension is not in the compile database either, because DuckDB's own build compiles it. Its staged sources are
# linted with the headers of a DuckDB checkout.
staged_extension_sources=$(printf '%s\n' "$staged_paths" | grep -E '^duckdb_extension/.*\.cpp$' || true)

if [ -n "$staged_extension_sources" ]; then
  if [ ! -f "${DUCKDB_SOURCE_DIR:-}/src/include/duckdb.hpp" ]; then
    echo "pre-commit: set DUCKDB_SOURCE_DIR (with a build machine: git config dse.buildDuckdbDirectory) to a DuckDB" \
      "2.0.1 checkout, so that the staged extension sources can be linted." >&2
    exit 1
  fi
  # shellcheck disable=SC2086: the paths are word-split on purpose; see the file-name note above.
  clang-tidy --quiet --header-filter='(duckdb_extension|src)/[a-z_]*\.h' $staged_extension_sources -- -std=c++23 \
    -march=x86-64-v3 -Wall -Wextra -Wconversion -Iduckdb_extension/src -Isrc -isystem "$DUCKDB_SOURCE_DIR/src/include"
fi

if [ -z "$staged_headers" ] && [ -z "$staged_build_files" ] && [ -z "$staged_sources" ]; then
  exit 0
fi

# clang-tidy reads the Debug compile database; configure it on first use, and again when a staged source
# file is missing from it (a new file enters the build through the CMake globs).
if [ ! -f build/debug/compile_commands.json ]; then
  cmake --preset debug >/dev/null
fi
for staged_source in $staged_sources; do
  if ! grep -q "$staged_source" build/debug/compile_commands.json; then
    cmake --preset debug >/dev/null
    break
  fi
done

if [ -n "$staged_headers" ] || [ -n "$staged_build_files" ]; then
  make lint
elif [ -n "$staged_sources" ]; then
  # shellcheck disable=SC2086: the paths are word-split on purpose; see the file-name note above.
  clang-tidy -p build/debug --quiet $staged_sources
fi
