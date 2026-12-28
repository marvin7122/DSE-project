#!/usr/bin/env bash
# E106: the samples of the counting loop (first lambda of place_grouped_values) by instruction, dense_duplicates with 16
# threads and 40 executions, for packed4 and count. Shows which addition ran and the share of the loop in all cycles.
cd ~/autoresearch/duckdb
source <(sed -n "/^declare -A q=(/,/^names=/p" run_shapes.sh)
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
for v in packed4 e106-count; do
  { printf "ATTACH \047%s\047 AS tpch (READ_ONLY);\nSET threads = 16;\nSET unchained_join = true;\n.output /dev/null\n" "$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb"
    for i in $(seq 40); do printf "%s;\n" "${q[dense_duplicates]}"; done; } | perf record -q -e cycles:u -o /tmp/e106-$v.perf -- bin/$v -readonly db/shapes.duckdb > /dev/null 2>&1
  nm -n bin/$v | awk "NF == 3" > /tmp/e106-$v.nm
  read -r a t s < <(grep -E "place_grouped_values.*UlmmE_.*_M_invoke" /tmp/e106-$v.nm | grep SizedBuildTupleILm16 | grep -v cold)
  n=$(awk -v a=$a "(\"x\" \$1) > (\"x\" a) { print \$1; exit }" /tmp/e106-$v.nm)
  objdump -d --no-show-raw-insn --start-address=0x$a --stop-address=0x$n bin/$v | grep -E "^ +[0-9a-f]+:" > /tmp/e106-$v.asm
  perf script --no-demangle -i /tmp/e106-$v.perf -F ip,sym,symoff | grep -E "place_grouped_values.*UlmmE_.*_M_invoke" | grep SizedBuildTupleILm16 | grep -v cold > /tmp/e106-$v.ip
  echo "== $v"
  total=$(perf script -i /tmp/e106-$v.perf -F ip | wc -l); python3 -I e106/loop.py /tmp/e106-$v.asm /tmp/e106-$v.ip $a $total

  rm -f /tmp/e106-$v.perf /tmp/e106-$v.nm /tmp/e106-$v.asm /tmp/e106-$v.ip
done
