# E103: the data, the cases and the locking, sourced by the other scripts.
sizes="786000 3050000 6200000 12500000 24000000 1000000 8000000"
database=$HOME/autoresearch/duckdb/e103/data.duckdb

# Print one case per line: rows, columns (one value, three small values that pack into one word, or three wide ones),
# match (all probe rows, or one in ten) and threads.
cases() {
  local n columns match threads
  for n in $sizes; do for columns in one packed; do for match in all tenth; do for threads in 1 16; do
    echo "$n $columns $match $threads"
  done; done; done; done
  for threads in 1 16; do echo "12500000 wide tenth $threads"; done
}

# The build side is fixed to the table that is written on the right, so that every case builds the table it names.
settings="SET disabled_optimizers = 'join_order,build_side_probe_side'"

# query <rows> <columns> <match>
query() {
  local values="sum(b.v)" key=k
  [ $2 != packed ] || values="sum(b.v), sum(b.v2), sum(b.v3)"
  [ $2 != wide ] || values="sum(b.w), sum(b.w2), sum(b.w3)"
  [ $3 = all ] || key=rare
  echo "SELECT sum(p.v), $values FROM p$1 p JOIN b$1 b ON p.$key = b.k"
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
