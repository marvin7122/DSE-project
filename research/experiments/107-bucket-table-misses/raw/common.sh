# E107: the data, the cases and the locking, sourced by the other scripts.
database=$HOME/autoresearch/duckdb/e107/data.duckdb
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
# Build rows of the two kinds of cases for fill levels of 0.48, 0.55 and 0.65.
large="8053064 9227469 10905190"  # one key column; more than 4.2 million rows and a tenth of the probe side
keys2="503316 576717 681574"      # two key columns

# Print one case per line: kind, build rows, columns, share of matching probe rows and threads.
cases() {
  local kind n columns match threads
  for kind in large keys2; do
    for n in $([ $kind = large ] && echo $large || echo $keys2); do
      for columns in narrow wide; do for match in tenth half; do for threads in 1 16; do
        echo "$kind $n $columns $match $threads"
      done; done; done
    done
  done
}

# query <kind> <rows> <columns> <match>
query() {
  local values="sum(b.v)"
  [ $3 = narrow ] || values="sum(b.w), sum(b.w2), sum(b.w3)"
  if [ $1 = large ]; then
    echo "SELECT sum(p.v), $values FROM a_p$2 p JOIN a_b$2 b ON p.$4 = b.k"
  else
    echo "SELECT sum(p.v), $values FROM k_p$2 p JOIN k_b$2 b ON p.${4}1 = b.k1 AND p.${4}2 = b.k2"
  fi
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
