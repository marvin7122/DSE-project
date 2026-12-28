# E108: the data, the cases and the locking, sourced by the other scripts.
database=$HOME/autoresearch/duckdb/e108/data.duckdb
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
# Build sides as <columns>:<buckets>:<rows>. Two key columns, so that DuckDB sends no membership filter to the probe scan.
# 2^18 buckets are 16 MiB and 2^22 are 256 MiB; the fill levels are 0.48 and 0.60 (narrow) or 0.52 (wide).
builds="narrow:18:503316 narrow:18:629145 narrow:22:8053064 narrow:22:10066329 wide:18:251658 wide:18:272629 wide:22:4026531 wide:22:4362076"
matches="0 10 50 100"  # Share of the probe rows that match, in percent.

# Print one case per line: columns, buckets (as a power of two), build rows, match share and threads.
cases() {
  local build columns buckets rows match threads
  for build in $builds; do
    IFS=: read -r columns buckets rows <<< "$build"
    for match in $matches; do for threads in 1 16; do echo "$columns $buckets $rows $match $threads"; done; done
  done
}

# query <columns> <build rows> <match share>
query() {
  local values="sum(b.v)"
  [ $1 = narrow ] || values="sum(b.w), sum(b.w2), sum(b.w3)"
  echo "SELECT count(*), sum(p.v), $values FROM p$2 p JOIN b$2 b ON p.m$3a = b.k1 AND p.m$3b = b.k2"
}

rotated() { local round=$1; shift; local list=("$@") i; for ((i = 0; i < $#; ++i)); do echo -n "${list[$(((i + round - 1) % ${#list[@]}))]} "; done; }

# Wait until less than 1.5 of the processors are busy over 3 seconds, so that nobody else computes.
idle() {
  local u n s rest u2 n2 s2
  while :; do
    read -r rest u n s rest < /proc/stat; sleep 3; read -r rest u2 n2 s2 rest < /proc/stat
    [ $((u2 + n2 + s2 - u - n - s)) -lt 450 ] && break
    sleep 10
  done
}

# locked <command...>: run one complete round under the build lock, then pause, so that a waiting process gets it.
locked() {
  ( flock 9; idle; echo "start $* $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; "$@"; echo "end $* $(date +%T)" ) 9>> $HOME/autoresearch/dse-build/build.lock
  sleep 5
}
