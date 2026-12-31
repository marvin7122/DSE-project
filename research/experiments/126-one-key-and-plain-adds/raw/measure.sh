#!/usr/bin/env bash
# E126: the timing of the two bounds with research/run_gate.sh in mode each: packed10, the throwaway and the
# byte-identical copy of packed10 in every round. Rounds are added by the width of the throwaway's interval only: the
# wrapper keeps the copy out of `query_gate more`, so that its pairs do not count as rounds of the throwaway.
set -euo pipefail
cd ~/autoresearch/duckdb/e126
trap 'touch ~/autoresearch/duckdb/e126/DONE_measure' EXIT
bin=$HOME/autoresearch/duckdb/bin
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
g++ -std=c++23 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -Iv-a/bench v-a/bench/query_gate.cpp \
  -o query_gate
flock -u 9; exec 9>&-
cat > more-without-copy.sh <<'INNER'
#!/usr/bin/env bash
arguments=("$@")
[ "${arguments[0]}" != more ] || unset 'arguments[-1]'
exec "$HOME/autoresearch/duckdb/e126/query_gate" "${arguments[@]}"
INNER
chmod +x more-without-copy.sh
cp ../e124/queries.tsv queries.tsv
plan() { # <threads> <executions> <limit> <query>...
  local threads=$1 executions=$2 limit=$3 name; shift 3
  for name in "$@"; do echo "$threads,$name,20,$executions,time-only,$limit"; done
}
a=(tpch21 tpch9 tpch5 tpch4 tpch3 tpch20 sparse_one_column sparse_duplicates dense_duplicates)
{ echo "threads,query,rounds,executions,measure"; plan 1 2 0.02 "${a[@]}"; plan 16 10 0.06 "${a[@]}"; } > plan-a.csv
{ echo "threads,query,rounds,executions,measure"; plan 1 2 0.02 tpch18 tpch13 tpch15 tpch17
  plan 16 10 0.06 tpch18 tpch13; } > plan-b.csv

# Stop before any timing if a comparison with DuckDB failed or if any timed query gives another result than packed10 with
# any timed number of threads.
for idea in a b; do
  grep -q "^0 failures" checks/release-$idea.txt || { echo "STOP: comparisons of e126-$idea failed"; exit 1; }
done
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
: > checks/results.txt
result() { # <binary> <threads> <database> <statements> <query>
  "$bin/$1" -readonly -csv "$3" ${4:+-c "$4"} -c "SET threads = $2" -c "SET unchained_join = true" -c \
    "SET unchained_aggregate = true" -c "${5%;}" > result-$1.csv
  [ -s result-$1.csv ] || { echo "STOP: no result from $1: $5"; exit 1; }
}
for idea in a b; do
  while IFS=, read -r threads name _; do
    IFS=$'\t' read -r _ file text once < <(awk -F'\t' -v name="$name" '$1 == name' queries.tsv)
    result packed10 "$threads" "$file" "$once" "$text"
    result e126-$idea "$threads" "$file" "$once" "$text"
    cmp -s result-packed10.csv result-e126-$idea.csv || {
      echo "STOP: DIFFERENT result: e126-$idea $name, $threads threads"; exit 1; }
    echo "same result: e126-$idea $name, $threads threads" >> checks/results.txt
  done < <(tail -n +2 plan-$idea.csv)
done
rm -f result-*.csv
flock -u 9; exec 9>&-
expected=$(($(cat plan-a.csv plan-b.csv | wc -l) - 2))
[ "$(wc -l < checks/results.txt)" = "$expected" ] || { echo "STOP: not every timed case was compared"; exit 1; }
echo "results equal in all $expected timed cases"

for idea in a b; do
  QUERY_GATE=$PWD/more-without-copy.sh v-a/research/run_gate.sh plan-$idea.csv queries.tsv bound-$idea each \
    $bin/packed10 $bin/e126-$idea $bin/packed10-control
  for name in e126-$idea packed10-control; do
    ./query_gate judge bound-$idea/times.csv bound-$idea/cycles.csv bound-$idea/plan.csv packed10 $name \
      > judge-$idea-$name.txt || true
  done
done
{ date --iso-8601=seconds; uname -r; uptime; (cd $bin && sha256sum packed10 packed10-control e126-a e126-b); } \
  > environment.txt
echo "measurement done"
