#!/usr/bin/env bash
# Print the code fingerprint of a source tree: SHA-256 over "<git blob id> <path>" of every file that determines the
# measured binaries (src/, bench/, tests/, and the build files), sorted by path.
#
# usage: research/fingerprint.sh --dir <source-dir>     fingerprint of files on disk (run on the benchmark server)
#        research/fingerprint.sh --tree <tree-ish>      fingerprint of a commit or tree (run by the commit-msg hook)
#
# Both forms give the same value for the same content, because both use git blob ids, which depend only on file
# content. This binds a benchmark artifact to exactly the code that was built and measured.
set -euo pipefail

code_paths=(src bench tests CMakeLists.txt CMakePresets.json Makefile)
mode=$1
target=$2

case "$mode" in
  --dir)
    cd "$target"
    find "${code_paths[@]}" -type f 2>/dev/null | LC_ALL=C sort | while IFS= read -r file_path; do
      echo "$(git hash-object "$file_path") $file_path"
    done | sha256sum | cut -d' ' -f1
    ;;
  --tree)
    git ls-tree -r "$target" -- "${code_paths[@]}" | awk -F'\t' '{split($1, f, " "); print f[3] " " $2}' |
      LC_ALL=C sort -k2 | sha256sum | cut -d' ' -f1
    ;;
  *)
    echo "usage: $0 --dir <source-dir> | --tree <tree-ish>" >&2
    exit 2
    ;;
esac
