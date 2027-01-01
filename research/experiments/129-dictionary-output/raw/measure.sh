#!/usr/bin/env bash
# E129: timing with research/run_gate.sh in mode each (one hold of the build lock per round and number of threads).
# Usage: measure.sh targets <rounds>        queries 99 62 22 2 59 57 47: DuckDB, A, B and the copy of packed11 against packed11
#        measure.sh rest <rounds>           every other query that builds a dictionary, and the ten shapes
#        measure.sh <name> <rounds> <threads,query>...    more rounds of some cases, all binaries
set -euo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e129; cd $e
run=$1; rounds=$2; shift 2
trap 'touch $e/DONE_measure_$run' EXIT
[ ! -e $run ] || { echo "STOP: $run exists"; exit 1; }
cat > duckdb <<WRAPPER
#!/bin/sh
sed -E 's/^SET (unchained_join|unchained_aggregate) = true;\$/SET \\1 = false;/' | $d/bin/packed11 "\$@"
WRAPPER
chmod +x duckdb
targets="tpcds99 tpcds62 tpcds22 tpcds2 tpcds59 tpcds57 tpcds47"
candidates=()
for name in ${CANDIDATES:-e129-a e129-b packed11-control}; do candidates+=($d/bin/$name); done
line() { # <threads> <query>
  if [ $1 = 1 ]; then echo "1,$2,$rounds,2,time-only,0.04"; else echo "16,$2,$rounds,5,time-only,0.06"; fi
}
{ echo "threads,query,rounds,executions,measure"
  case $run in
    targets) for n in $targets; do line 1 $n; line 16 $n; done ;;
    rest)
      { awk -F, '$6 > 0 { print $1 }' checks/results-1.csv checks/results-16.csv; cut -f1 $d/e117/shapes.tsv; } | sort -uV |
        grep -vxF -f <(tr ' ' '\n' <<< "$targets") | while read -r n; do line 1 $n; line 16 $n; done ;;
    *) for key; do line ${key%,*} ${key#*,}; done ;;
  esac; } > plan-$run.csv
[ $run != targets ] || candidates=($e/duckdb "${candidates[@]}")
if grep -qE ',(tpcds99|tpcds62|tpcds22|tpcds2|tpcds59|tpcds57|tpcds47),' plan-$run.csv && [ $run != targets ]; then
  candidates=($e/duckdb "${candidates[@]}")
fi
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}
  (cd $d/bin && sha256sum packed11 packed11-control e129-*); } > environment-$run.txt
began=$(date +%s)
timeout -k 30 14400 gate/run_gate.sh plan-$run.csv all.tsv $run each $d/bin/packed11 "${candidates[@]}"
echo "$run: $(($(date +%s) - began)) s"
for name in "${candidates[@]##*/}"; do
  $d/e128/query_gate judge $run/times.csv $run/cycles.csv $run/plan.csv packed11 $name > judge-$run-$name.txt || true
done
date --iso-8601=seconds >> environment-$run.txt
echo "$run done"
