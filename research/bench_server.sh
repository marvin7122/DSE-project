#!/usr/bin/env bash
# Run the measurements of research/PROTOCOL.md on the benchmark server from a local checkout.
#
# usage: research/bench_server.sh check [minutes]
#        research/bench_server.sh experiment <NNN-slug> [rounds] [kpi options...]
#        research/bench_server.sh fetch <NNN-slug>
#        research/bench_server.sh report [out-dir]
#
#   check       succeeds only if this account holds the reservation for the next [minutes] (default 60) and nobody
#               else loads the server; every other command runs it first
#   experiment  A/B experiment (steps 3 to 5 of the protocol): A = HEAD, B = the working tree. Runs the local
#               correctness gate (`make`), copies both trees to the server, builds them there, runs `run_ab.sh`
#               detached from the SSH session, and copies kpis_a.csv, kpis_b.csv, ab.csv, environment.txt,
#               fingerprints.txt (and the local tests.txt) into research/experiments/<NNN-slug>/
#   fetch       waits for a detached run and copies its results, for example after the VPN dropped
#   report      the performance report of `tools/perf/run_perf_report.sh --full` on the server, for the working tree;
#               copies it to [out-dir] (default research/perf-reports/<date>-<commit>) and plots it locally
#
# Configuration, in the environment or in the untracked file research/bench_server.env:
#   DSE_BENCH_HOST         SSH host of the server (default: bench-server; an alias of ~/.ssh/config)
#   DSE_BENCH_SHEET_CSV    CSV export URL of the reservation sheet's current week (from the server's login message:
#                          the sheet's /edit link with /export?format=csv instead of /edit). Not committed: the sheet
#                          is the course's, not this project's.
#   DSE_BENCH_USER         the account in the sheet (default: the login name on the server)
#   DSE_BENCH_DIR          working directory on the server (default: dse-bench, in the home directory)
#   DSE_BENCH_FORCE=1      skip the reservation check (a shared slot, or a slot the sheet does not show); the load
#                          check still runs
#   PYTHON                 Python with matplotlib for the plots of `report` (default: python3)
set -euo pipefail

repo_root=$(git rev-parse --show-toplevel)
cd "$repo_root"
if [ -f research/bench_server.env ]; then
  # shellcheck source=/dev/null
  . research/bench_server.env
fi
host=${DSE_BENCH_HOST:-bench-server}
remote_base=${DSE_BENCH_DIR:-dse-bench}
python=${PYTHON:-python3}
ssh_options=(-o BatchMode=yes -o ConnectTimeout=10 -o ServerAliveInterval=30)

say() { echo "bench_server: $*" >&2; }
fail() {
  say "$*"
  exit 1
}
on_server() { ssh "${ssh_options[@]}" "$host" "$@"; }

usage() {
  sed -n '3,7p' "$0" | sed 's/^# \{0,1\}//' >&2
  exit 2
}

#_______________________________________________________________________________________________________________________
# The reservation: every half-hour slot from now to now + $1 minutes must hold this account. The sheet's first tab is a
# week grid: the top-left cell is the Monday as dd.mm, then one row per slot ("HH:MM - HH:MM"), one column per day.
check_reservation() {
  local minutes=$1 account=$2
  if [ "${DSE_BENCH_FORCE:-0}" = 1 ]; then
    say "reservation check skipped (DSE_BENCH_FORCE=1)"
    return
  fi
  [ -n "${DSE_BENCH_SHEET_CSV:-}" ] || fail "DSE_BENCH_SHEET_CSV is not set (see the header of $0)"
  curl -fsSL -m 20 "$DSE_BENCH_SHEET_CSV" | TZ=Europe/Berlin "$python" -I -c '
import csv, datetime, io, sys
account, minutes = sys.argv[1].lower(), int(sys.argv[2])
rows = list(csv.reader(io.StringIO(sys.stdin.read())))
now = datetime.datetime.now()
monday = now.date() - datetime.timedelta(days=now.weekday())
if not rows or rows[0][0].strip() != monday.strftime("%d.%m"):
    shown = rows[0][0] if rows else "nothing"
    sys.exit(f"the sheet shows the week of {shown}, not of {monday:%d.%m}: reserve in the right tab, or set DSE_BENCH_FORCE=1")
slots = {row[0].strip()[:5]: row for row in rows[1:] if row and row[0][:2].isdigit()}
start = now.replace(minute=now.minute - now.minute % 30, second=0, microsecond=0)
slot_count = (now.minute % 30 + minutes + 29) // 30
problems = []
for index in range(slot_count):
    slot = start + datetime.timedelta(minutes=30 * index)
    if slot.date() != now.date():
        problems.append(f"{slot:%a %H:%M}: another day, not checked; reserve it and set DSE_BENCH_FORCE=1")
        continue
    row = slots.get(f"{slot:%H:%M}")
    cell = row[1 + slot.weekday()].strip() if row and len(row) > 1 + slot.weekday() else ""
    if cell.lower() != account:
        owner = "free" if not cell else "shared" if cell.lower().startswith("shared") else "another account"
        problems.append(f"{slot:%a %H:%M}: {owner}")
if problems:
    sys.exit("not reserved for " + account + ":\n  " + "\n  ".join(problems))
print(f"reserved for {account} until at least {start + datetime.timedelta(minutes=30 * slot_count):%H:%M}")
' "$account" "$minutes" || fail "reservation check failed"
}

#_______________________________________________________________________________________________________________________
# The load: no other logged-in account, a 1-minute load average below 1.5, and no process of another account above
# 5 % CPU. Prints counts only, no names of other accounts.
check_load() {
  # shellcheck disable=SC2016  # The variables expand on the server.
  on_server 'me=$(id -un)
    load=$(cut -d" " -f1 /proc/loadavg)
    users=$(who | awk "{print \$1}" | sort -u | grep -vxc "$me" || true)
    busy=$(ps -eo user:32=,pcpu= | awk -v me="$me" "\$1 != me && \$1 != \"root\" && \$2 > 5" | wc -l)
    echo "load $load, other logged-in accounts $users, busy processes of other accounts $busy"
    awk -v l="$load" "BEGIN {exit !(l < 1.5)}" && [ "$users" = 0 ] && [ "$busy" = 0 ]' ||
    fail "the server is not idle"
}

check() {
  local minutes=${1:-60} account
  account=${DSE_BENCH_USER:-$(on_server id -un)} || fail "cannot reach $host (VPN?)"
  check_reservation "$minutes" "$account"
  check_load
  say "ok: $host is reserved and idle"
}

#_______________________________________________________________________________________________________________________
# Copy a source tree to $2 on the server, replacing what was there: $1 = "HEAD" for the last commit, "worktree" for the
# working tree (tracked and untracked files, without ignored ones such as build/).
copy_tree() {
  local which=$1 target=$2
  on_server "rm -rf '$target' && mkdir -p '$target'"
  if [ "$which" = HEAD ]; then
    git archive --format=tar HEAD
  else
    git ls-files -z --cached --others --exclude-standard |
      while IFS= read -r -d '' file_path; do [ -e "$file_path" ] && printf '%s\0' "$file_path"; done |
      tar --null --files-from=- -cf -
  fi | on_server "tar -xf - -C '$target'"
}

# Start $2 (a shell command) detached in $1 on the server, so that it survives a dropped SSH connection.
start_detached() {
  local job_dir=$1 command=$2
  printf '%s\n' "set -euo pipefail" "$command" "touch job.ok" | on_server "cd '$job_dir' && cat > job.sh"
  on_server "cd '$job_dir' && rm -f job.ok && setsid nohup bash job.sh > job.log 2>&1 < /dev/null &
    echo \$! > '$job_dir/job.pid'"
}

# Wait for the detached job in $1 on the server, showing its progress, and fail if it failed.
follow() {
  local job_dir=$1
  on_server "cd '$job_dir' && tail -n +1 -f --pid=\$(cat job.pid) job.log; test -f job.ok" ||
    fail "the job in $host:$job_dir failed or was cut off: see $host:$job_dir/job.log, then run fetch again"
}

experiment() {
  local slug=$1 rounds=${2:-9}
  shift $(($# >= 2 ? 2 : 1))
  local kpi_options="$*"
  [[ "$slug" =~ ^[0-9]{3}-[a-z0-9-]+$ ]] || fail "the experiment name must look like 030-pipelined-probe-large"
  local local_dir=research/experiments/$slug job_dir=$remote_base/$slug
  mkdir -p "$local_dir"

  say "step 3: correctness gate (make: Debug, sanitizers, all tests)"
  make > "$local_dir/gate.log" 2>&1 || fail "the gate failed, see $local_dir/gate.log; nothing was measured"
  grep -E 'tests passed|Total Test time' "$local_dir/gate.log" > "$local_dir/tests.txt"
  rm "$local_dir/gate.log"

  check 90
  say "copying A (HEAD $(git rev-parse --short HEAD)) and B (working tree) to $host:$job_dir"
  copy_tree HEAD "$job_dir/a"
  copy_tree worktree "$job_dir/b"
  start_detached "$job_dir" "
for side in a b; do (cd \$side && cmake --preset release > /dev/null && cmake --build --preset release); done
{
  echo candidate_fingerprint: \$(b/research/fingerprint.sh --dir b)
  echo reference_fingerprint: \$(b/research/fingerprint.sh --dir a)
  echo candidate_kpi_bench_sha256: \$(sha256sum < b/build/release/bench/kpi_bench | cut -d' ' -f1)
  echo reference_kpi_bench_sha256: \$(sha256sum < a/build/release/bench/kpi_bench | cut -d' ' -f1)
} > fingerprints.txt
b/research/run_ab.sh out a/build/release/bench b/build/release/bench $rounds $kpi_options
cp fingerprints.txt out/"
  fetch "$slug"
}

fetch() {
  local slug=$1
  local local_dir=research/experiments/$slug job_dir=$remote_base/$slug
  follow "$job_dir"
  mkdir -p "$local_dir"
  for file_name in kpis_a.csv kpis_b.csv ab.csv environment.txt fingerprints.txt; do
    on_server "cat '$job_dir/out/$file_name'" > "$local_dir/$file_name"
  done
  say "results in $local_dir:"
  cat "$local_dir/ab.csv"
  say "next: decide with the rule of PROTOCOL.md step 5, then write $local_dir/README.md and the LOG.md entry"
}

report() {
  local suffix
  suffix=$(git diff --quiet HEAD && echo "" || echo "-dirty")
  local out_dir=${1:-research/perf-reports/$(date +%Y-%m-%d)-$(git rev-parse --short HEAD)$suffix}
  local job_dir=$remote_base/report
  check 120
  say "copying the working tree to $host:$job_dir"
  copy_tree worktree "$job_dir/src"
  # FlameGraph at a fixed commit, if the server can reach GitHub; without it the report has no flame graph.
  start_detached "$job_dir" "
[ -d FlameGraph ] || git clone -q https://github.com/brendangregg/FlameGraph.git FlameGraph || true
git -C FlameGraph checkout -q 41fee1f99f9276008b7cd112fca19dc3ea84ac32 2> /dev/null || true
cd src
for preset in release profile; do cmake --preset \$preset > /dev/null && cmake --build --preset \$preset; done
rm -rf ../out
PROFILE_BENCH_DIR=build/profile/bench FLAMEGRAPH_DIR=\$PWD/../FlameGraph \
  tools/perf/run_perf_report.sh build/release/bench ../out --full"
  follow "$job_dir"
  mkdir -p "$out_dir"
  on_server "tar -cf - -C '$job_dir/out' ." | tar -xf - -C "$out_dir"
  if "$python" -c 'import matplotlib' 2> /dev/null; then
    "$python" tools/perf/plot_figures.py "$out_dir" > /dev/null
    say "report in $out_dir (summary.md, figures/)"
  else
    say "raw report in $out_dir. For summary.md and the plots, install matplotlib (or set PYTHON) and run"
    say "  python3 tools/perf/plot_figures.py $out_dir"
  fi
}

case "${1:-}" in
  check)
    shift
    check "$@"
    ;;
  experiment)
    [ $# -ge 2 ] || usage
    shift
    experiment "$@"
    ;;
  fetch)
    [ $# -eq 2 ] || usage
    fetch "$2"
    ;;
  report)
    shift
    report "$@"
    ;;
  *) usage ;;
esac
