#!/usr/bin/env bash
# E098 part 2a: huge pages of the running process (largest AnonHugePages of /proc/<pid>/smaps_rollup) and peak memory.
source "$(dirname "$0")/common.sh"
quiet verify; others
echo "query,variant,process,max_anon_huge_kib,max_rss_kib" > $r/memory.csv
tpch9=$(query_of 9); tpch18=$(query_of 18)
statements() { # <name>
  local text i
  if [[ $1 == tpch* ]]; then
    text=$tpch9; [ $1 = tpch18 ] && text=$tpch18
    printf 'SET threads = 16;\nSET unchained_join = true;\nSET unchained_aggregate = true;\n.output /dev/null\n'
  else
    text=${q[$1]}
    printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = 16;\nSET unchained_join = true;\n.output /dev/null\n" "$tpch"
  fi
  for i in 1 2 3 4 5; do echo "${text%;};"; done
}
for process in 1 2 3; do for name in tpch9 tpch18 sparse_three_columns dense_orders_three_columns; do for variant in $(rotated $process plain shim glibc both); do
  database=db/shapes.duckdb; [[ $name == tpch* ]] && database=$tpch
  statements $name > $r/statements
  /usr/bin/time -f %M -o $r/rss e098/duck-$variant -readonly $database < $r/statements > /dev/null 2>&1 &
  job=$!; huge=0
  while kill -0 $job 2> /dev/null; do
    pid=$(pgrep -P $job | head -1)
    if [ -n "$pid" ]; then
      now=$(awk '/^AnonHugePages/ { print $2 }' /proc/$pid/smaps_rollup 2> /dev/null); ((${now:-0} > huge)) && huge=$now
    fi
    sleep 0.02
  done
  echo "$name,$variant,$process,$huge,$(cat $r/rss)" >> $r/memory.csv
done; done; done
rm $r/rss $r/statements; echo "end verify $(date +%T)"
