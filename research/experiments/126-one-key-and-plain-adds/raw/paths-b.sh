#!/usr/bin/env bash
# E126: evidence that e126-b takes the plain path (add_runs<1>) with 1 thread and the atomic one (add_runs<0>) with 16,
# and the number of instructions with a lock prefix in the functions of each path.
cd ~/autoresearch/duckdb
e=$PWD/e126; trap 'touch $e/DONE_paths_b' EXIT
source e108/common.sh
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9
for n in 13 15 17 18; do
  text=$(bin/packed10 -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $n")
  for threads in 1 16; do
    perf record -q -o $e/perf.data -F 20000 -- bin/e126-b -readonly $tpch -c "SET threads = $threads" -c \
      "SET unchained_aggregate = true" -c "SET unchained_join = true" -c ".output /dev/null" -c "${text%;}" \
      > /dev/null 2>&1
    echo "q$n, $threads threads, samples by path (share of all samples):"
    perf report -i $e/perf.data --no-children --percent-limit 0 2>/dev/null | \
      grep -oE "^ +[0-9.]+% .*(add_runs|sum_values|count_values)<[^>]*\(dse::Addition\)[01]>" | \
      sed -E 's/^ +([0-9.]+)% .*(add_runs|sum_values|count_values)<.*\(dse::Addition\)([01])>.*/\1 \2 \3/' | \
      awk '{ share[$2 "<" $3 ">"] += $1 } END { for (name in share) print "  " name, share[name] "%" }'
  done
done
for path in 0 1; do
  count=$(objdump -d -C --no-show-raw-insn bin/e126-b | awk -v path="(dse::Addition)$path>" \
    '/^[0-9a-f]+ </ { inside = index($0, path) > 0 } inside && /\tlock / { ++n } END { print n + 0 }')
  echo "instructions with a lock prefix in the functions of path $path: $count"
done
rm -f $e/perf.data
flock -u 9
