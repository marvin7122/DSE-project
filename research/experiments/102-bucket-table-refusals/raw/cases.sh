# E102: the data and the 40 cases, sourced by the other scripts.
sizes="720720 1150000 1500000 9200000 12000000"
database=$HOME/autoresearch/duckdb/e102/data.duckdb
# query <rows> <one|three> <all|tenth>
query() {
  local values="sum(b.v)" key=k
  [ $2 = one ] || values="sum(b.v), sum(b.v2), sum(b.v3)"
  [ $3 = all ] || key=rare
  echo "SELECT sum(p.v), $values FROM p$1 p JOIN b$1 b ON p.$key = b.k"
}
rotated() { local round=$1; shift; local list=("$@") i; for ((i = 0; i < $#; ++i)); do echo -n "${list[$(((i + round - 1) % ${#list[@]}))]} "; done; }
