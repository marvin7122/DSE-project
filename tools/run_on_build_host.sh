#!/usr/bin/env bash
# Run a make target or a command for this tree on the build machine. Nothing is compiled, tested or linted here.
#
# usage: tools/run_on_build_host.sh [--index | --commit <sha>] <make target | command> [arguments...]
#   without an option   the working tree (tracked files and untracked files that are not ignored)
#   --index             the content of the git index: what the next commit would contain
#   --commit <sha>      the content of one commit
#
# Configuration, in the local git config (never committed, the repository is public):
#   dse.buildHost              ssh destination of the build machine (required)
#   dse.buildDirectory         directory there, absolute or relative to the home directory (default: autoresearch/dse-build)
#   dse.buildSshOptions        more options for ssh, separated by spaces
#   dse.buildDuckdbDirectory   DuckDB source checkout there, exported as DUCKDB_SOURCE_DIR
#
# The tree is copied to <directory>/<worktree>, stale files are deleted and build/ is kept, so that builds are
# incremental. The command runs while holding the lock <directory>/build.lock, which measurement scripts hold too
# (research/PROTOCOL.md): nothing is compiled while something is measured. The exit status is the command's.
# If <directory>/tools-venv/bin exists, it comes first in PATH (clang-tidy, where the system has none).
set -euo pipefail

say() { echo "run_on_build_host: $*" >&2; }
fail() {
  say "$*"
  exit 1
}

source_kind=worktree
commit=
case ${1:-} in
  --index)
    source_kind=index
    shift
    ;;
  --commit)
    [ $# -ge 2 ] || fail "--commit needs a commit"
    source_kind=commit
    commit=$2
    shift 2
    ;;
esac
[ $# -ge 1 ] || fail "usage: $0 [--index | --commit <sha>] <make target | command> [arguments...]"

repo_root=$(git rev-parse --show-toplevel)
cd "$repo_root"
host=$(git config --get dse.buildHost) || fail "no build machine: set 'git config dse.buildHost <ssh destination>'"
directory=$(git config --get dse.buildDirectory || echo autoresearch/dse-build)
duckdb_directory=$(git config --get dse.buildDuckdbDirectory || true)
# The paths go into remote command lines, so they are restricted to characters that need no quoting.
for path in "$directory" "$duckdb_directory"; do
  case $path in
    *[!A-Za-z0-9_./-]*) fail "unsupported character in the configured path '$path'" ;;
  esac
done
read -r -a extra_ssh_options <<< "$(git config --get dse.buildSshOptions || true)"
ssh_command=(ssh -o BatchMode=yes -o ConnectTimeout=15 -o ServerAliveInterval=30 "${extra_ssh_options[@]}")
# One directory per worktree: the name for people, the checksum of the path to tell equal names apart.
tree_name="$(basename "$repo_root" | tr -c 'A-Za-z0-9_.\n-' _)-$(printf %s "$repo_root" | cksum | cut -d' ' -f1)"

staging=$(mktemp -d)
trap 'rm -rf "$staging"' EXIT
case $source_kind in
  index) git checkout-index --all --prefix="$staging/" ;;
  commit) git archive "$commit" | tar -x -C "$staging" ;;
  worktree)
    git ls-files -z --cached --others --exclude-standard |
      while IFS= read -r -d '' file; do
        if [ -e "$file" ] || [ -L "$file" ]; then printf '%s\0' "$file"; fi
      done |
      xargs -0 -r cp -P --preserve=mode --parents -t "$staging"
    ;;
esac

"${ssh_command[@]}" "$host" "mkdir -p '$directory/$tree_name.incoming' '$directory/$tree_name'" ||
  fail "cannot use the build machine (dse.buildHost). Is it reachable (VPN)? Nothing is built here instead."
# Compare by content and do not copy times: an unchanged file keeps its time on the build machine, a changed one gets a
# new one, so the incremental build sees exactly the changes.
rsync -rlp --checksum --delete -e "${ssh_command[*]}" "$staging/" "$host:$directory/$tree_name.incoming/" ||
  fail "copying the tree to the build machine failed"

say "running on the build machine ($source_kind): $*"
status=0
# The second copy happens under the lock, so that a tree never changes while it is built.
"${ssh_command[@]}" "$host" "bash -s -- $(printf '%q ' "$directory" "$tree_name" "$duckdb_directory" "$@")" <<'REMOTE' || status=$?
set -euo pipefail
directory=$1 tree_name=$2 duckdb_directory=$3
shift 3
cd "$HOME"
directory=$(cd "$directory" && pwd)
exec 9>> "$directory/build.lock"
if ! flock -n 9; then
  echo "run_on_build_host: waiting for the lock $directory/build.lock (a measurement or another build holds it)" >&2
  flock 9
fi
if [ -n "$duckdb_directory" ]; then
  export DUCKDB_SOURCE_DIR
  DUCKDB_SOURCE_DIR=$(cd "$duckdb_directory" && pwd)
fi
if [ -d "$directory/tools-venv/bin" ]; then export PATH="$directory/tools-venv/bin:$PATH"; fi
rsync -rlp --checksum --delete --exclude=/build/ --exclude=/report/build/ "$directory/$tree_name.incoming/" "$directory/$tree_name/"
cd "$directory/$tree_name"
# A target of the Makefile needs no `make` in front.
if grep -q "^$1:" Makefile; then set -- make "$@"; fi
"$@" < /dev/null
REMOTE
if [ "$status" -eq 255 ]; then
  say "the connection to the build machine failed"
elif [ "$status" -ne 0 ]; then
  say "failed on the build machine with exit status $status"
fi
exit "$status"
