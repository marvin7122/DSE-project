#!/usr/bin/env bash
# E112: (a) dense_three_columns split into the misses of the value array and of the stored rows (throwaways); (b) the same
# join with the brand as an integer code, which the join packs into the tuple, instead of the text in a stored row.
cd ~/autoresearch/duckdb; r=e112/coded; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb; db=$PWD/e112/coded.duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
[ -e $db ] || bin/packed6 $db -c "ATTACH '$tpch' AS tpch (READ_ONLY);
  CREATE TABLE part_text AS SELECT p_partkey, p_retailprice, p_size, p_brand FROM tpch.part ORDER BY p_partkey;
  CREATE TABLE part_coded AS SELECT p_partkey, p_retailprice, p_size, CAST(substr(p_brand, 7) AS INTEGER) AS brand_code FROM tpch.part ORDER BY p_partkey;" > /dev/null
declare -A q=(
  [text]="SELECT sum(l_extendedprice), sum(p_retailprice), sum(p_size), sum(length(p_brand)) FROM tpch.lineitem JOIN part_text ON l_partkey = p_partkey"
  [coded]="SELECT sum(l_extendedprice), sum(p_retailprice), sum(p_size), sum(brand_code) FROM tpch.lineitem JOIN part_coded ON l_partkey = p_partkey"
  [brandonly]="SELECT sum(l_extendedprice), sum(length(p_brand)) FROM tpch.lineitem JOIN part_text ON l_partkey = p_partkey"
  [intsonly]="SELECT sum(l_extendedprice), sum(p_retailprice), sum(p_size) FROM tpch.lineitem JOIN part_text ON l_partkey = p_partkey"
  [nocolumn]="SELECT sum(l_extendedprice) FROM tpch.lineitem JOIN part_text ON l_partkey = p_partkey")
run() { # <binary> <threads> <shape> <setting> <output>
  { printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = %s;\nSET unchained_join = %s;\n" "$tpch" "$2" "$4"
    for repetition in $(seq 0 15); do printf '.timer off\n.output\n.print @%s,%s\n.output /dev/null\n.timer on\n%s;\n' "$3" "$repetition" "${q[$3]}"; done
  } | "bin/$1" -readonly $db 2>&1 | awk -v OFS=, '/^@/ { l = substr($0, 2) } /Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print l, $(i + 1) } /[Ee]rror/ { print > "/dev/stderr" }' >> "$5"; }
for shape in text coded brandonly intsonly nocolumn; do bin/packed6 -readonly $db -c "ATTACH '$tpch' AS tpch (READ_ONLY)" -c "SET unchained_join=true" -c "EXPLAIN ${q[$shape]}" | grep -c UNCHAINED; done
for threads in 16 1; do for round in 1 2 3 4; do
  flock 9; until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done; echo "start threads=$threads round=$round $(date +%T)"
  list=(packed6:text:true packed6:coded:true e112-rowsmall:text:true e109-small:text:true packed6:text:false packed6:coded:false packed6:brandonly:true packed6:intsonly:true packed6:nocolumn:true)
  k=$((round - 1)); for c in "${list[@]:$k}" "${list[@]:0:$k}"; do IFS=: read -r v shape setting <<< "$c"; out=$r/$v-$shape-$setting-${threads}threads-round$round.csv; echo "shape,repetition,seconds" > $out; run $v $threads $shape $setting $out; done
  flock -u 9; sleep 5
done; done
