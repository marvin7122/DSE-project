#!/usr/bin/env bash
# E114: instructions of one execution of every TPC-H query and every shape with 1 thread, packed6 and the new source.
cd ~/autoresearch/duckdb; r=e114/instructions.csv
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb; shapes=$PWD/db/shapes.duckdb
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
echo "binary,name,instructions" > $r
count() { # <binary> <name> <database> <statement before> <query>
  perf stat -x, -e instructions -o e114/perf.txt "bin/$1" -readonly "$3" -c "$4" -c "SET threads = 1" -c "SET unchained_join = true" -c "SET unchained_aggregate = true" -c "${5%;}" > /dev/null || echo "error: $1 $2"
  awk -F, -v OFS=, -v b="$1" -v n="$2" '$3 ~ /^instructions/ { print b, n, $1 }' e114/perf.txt >> $r; }
for v in packed6 e114-new1; do
  for n in $(seq 22); do count $v tpch$n $tpch "SELECT 1" "$(bin/packed6 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $n")"; done
  for name in "${names[@]}"; do count $v $name $shapes "ATTACH '$tpch' AS tpch (READ_ONLY)" "${q[$name]}"; done
done
awk -F, '$1 == "packed6" { base[$2] = $3 } $1 == "e114-new1" { printf "%-28s %15.0f %15.0f %.4f\n", $2, base[$2], $3, $3 / base[$2] }' $r
