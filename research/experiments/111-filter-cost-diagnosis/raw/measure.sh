#!/usr/bin/env bash
# E111: total times, build and probe times, and cache and TLB misses of the seven cases, 1 thread. Every round of all
# binaries holds the build lock; between rounds it is free.
cd ~/autoresearch/duckdb; source e108/common.sh; r=results/e111; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
cases="sparse_one_column sparse_one_null sparse_text dense_duplicates dense_skewed sparse_three_columns synthetic_8m"
plain="packed4 e108-control e111-base-l2 e111-base-l3 e108-adaptive e111-c-l2 e111-c-l3 e111-built e111-neither"
timers="e111-t-base e111-t-c e111-t-built e111-t-neither"
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum $plain $timers); } > $r/environment.txt

# run <binary> <case>: one process that runs the query 6 times with the unchained join, as E108 measured the case: a
# shape alternates with DuckDB's join and is timed by the shell, the synthetic join by EXPLAIN ANALYZE.
run() {
  if [ $2 = synthetic_8m ]; then
    { printf 'SET threads = 1;\nSET unchained_join = true;\n'
      for repetition in 0 1 2 3 4 5; do printf 'EXPLAIN (ANALYZE, FORMAT JSON) %s;\n' "$(query narrow 8053064 100)"; done
    } | bin/$1 -noheader -list -readonly $database 2>&1 |
      awk '/"query": \{/ { in_query = 1 } in_query && /"total_time":/ { sub(/.*"total_time": */, ""); sub(/,.*/, ""); print "total", $0; in_query = 0 } /^E111/ || /[Ee]rror:/'
  else
    { printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = 1;\n" $tpch
      for repetition in 0 1 2 3 4 5; do for setting in true false; do
        printf '.timer off\nSET unchained_join = %s;\n.output\n.print @%s\n.output /dev/null\n.timer on\n%s;\n.timer off\n.output\n' $setting $setting "${q[$2]}"
      done; done; } | bin/$1 -readonly db/shapes.duckdb 2>&1 |
      awk '/^@/ { setting = substr($0, 2) } /Run Time/ && setting == "true" { for (i = 1; i < NF; ++i) if ($i == "real") print "total", $(i + 1) } /^E111/ || /[Ee]rror:/'
  fi
}

time_round() { # <round>
  local name v
  for name in $cases; do
    for v in $(rotated $1 $plain $timers); do
      run $v $name | awk -v OFS=, -v label=$name,$v,$1 '
        /^total/ { print label, "total", totals++, $2 }
        /^E111/ { split($2, b, "="); split($3, p, "="); print label, "build", builds, b[2] / 1e9; print label, "probe", builds++, p[2] / 1e9 }
        /[Ee]rror/ { print > "/dev/stderr" }' >> $r/times.csv
    done
  done
}

misses_round() { # <process>
  local name v db
  for name in $cases; do
    for v in $(rotated $1 packed4 e108-adaptive e111-built e111-neither); do
      { if [ $name = synthetic_8m ]; then echo "SET threads = 1; SET unchained_join = true; $(query narrow 8053064 100);"
        else echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[$name]};"; fi
      } > e111/query.sql
      db=db/shapes.duckdb; [ $name != synthetic_8m ] || db=$database
      perf stat -x , -o e111/counts.txt -e task-clock:u,instructions:u,cache-misses:u,dTLB-load-misses:u,page-faults:u -- bin/$v -readonly $db < e111/query.sql > /dev/null 2>&1
      awk -F, -v OFS=, -v label=$name,$v,$1 '$1 ~ /^[0-9]/ { print label, $3, $1 }' e111/counts.txt >> $r/misses.csv
    done
  done
}

echo "case,binary,round,phase,repetition,seconds" > $r/times.csv
for round in 1 2 3 4 5 6; do locked time_round $round; done
echo "case,binary,process,event,value" > $r/misses.csv
for process in 1 2 3; do locked misses_round $process; done
echo "time rows: $(($(wc -l < $r/times.csv) - 1)) (expected $((7 * 6 * 6 * (9 + 4 * 3))))"
echo "miss rows: $(($(wc -l < $r/misses.csv) - 1)) (expected $((7 * 4 * 3 * 5)))"
