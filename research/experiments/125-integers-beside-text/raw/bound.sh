#!/usr/bin/env bash
# E125: paired starts of two shells. Usage: bound.sh <output directory> <queries.tsv> <rounds> <baseline> <candidate>
# A round starts both shells next to each other for every query and thread count, the order turned around in every
# second round. A start is one DuckDB process with one cold and 3 warm executions. One hold of the build lock per round.
# A start beside which other processes used more than 150 ms of processor time (or a twentieth of its wall time, if
# more) is repeated.
set -euo pipefail
cd ~/autoresearch/duckdb
source e108/common.sh
out=$1; queries=$2; rounds=$3; baseline=$4; candidate=$5
[ ! -e $out ] || { echo "error: $out exists"; exit 1; }; mkdir -p $out
echo "threads,query,round,binary,execution,microseconds" > $out/times.csv
echo "threads,query,round,binary,instructions,cycles" > $out/counters.csv
echo "threads,query,round,binary,other_ms,wall_ms" > $out/discarded.csv
ticks=$(getconf CLK_TCK)
busy() { local l u n s i w q r st rest; read -r l u n s i w q r st rest < /proc/stat; echo $(((u + n + s + q + r + st) * 1000 / ticks)); }
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT

start() { # <threads> <query> <round> <binary> <database> <setup> <sql>
  local threads=$1 name=$2 round=$3 binary=$4 attempt before began other wall limit i
  { printf '.mode csv\n.headers off\nSET threads = %s;\nSET unchained_join = true;\nSET unchained_aggregate = true;\n' "$threads"
    [ "$threads" = 1 ] || echo "SET pin_threads = 'on';"
    [ -z "$6" ] || echo "$6"
    echo "SELECT 'MARK', epoch_us(now());"
    for i in 0 1 2 3; do printf ".output /dev/null\n%s;\n.output\nSELECT 'MARK', epoch_us(now());\n" "$7"; done
  } > $work/query.sql
  for attempt in $(seq 1 60); do
    before=$(busy); began=$(date +%s%N)
    perf stat -x ';' -o $work/counts -e task-clock,instructions,cycles -- bin/$binary -readonly "$5" < $work/query.sql > $work/marks 2> $work/errors
    wall=$((($(date +%s%N) - began) / 1000000))
    other=$(($(busy) - before - $(awk -F';' '$3 ~ /^task-clock/ { printf "%d", $1 }' $work/counts)))
    ! grep -q Error $work/errors || { echo "error: $name with $binary: $(head -3 $work/errors)"; return 1; }
    limit=$((wall / 20 > 150 ? wall / 20 : 150))
    ((other > limit)) || break
    echo "$threads,$name,$round,$binary,$other,$wall" >> $out/discarded.csv
    ((attempt < 60)) || { echo "error: other processes keep computing during $name"; return 1; }
    sleep 2
  done
  awk -F, -v OFS=, -v prefix="$threads,$name,$round,$binary" '
    /^"?MARK"?,/ { gsub(/\r/, ""); if (++marks > 2) print prefix, marks - 2, $2 - last; last = $2 }
    END { if (marks != 5) exit 1 }' $work/marks >> $out/times.csv
  echo "$threads,$name,$round,$binary,$(awk -F';' '$3 ~ /^instructions/ { i = $1 } $3 ~ /^cycles/ { c = $1 } END { print i "," c }' $work/counts)" >> $out/counters.csv
}

round_of_all() { # <round>
  local round=$1 threads name database sql setup pair binary
  for threads in 1 16; do
    while IFS=$'\t' read -r name database sql setup; do
      pair="$baseline $candidate"; ((round % 2)) || pair="$candidate $baseline"
      for binary in $pair; do start $threads $name $round $binary "$database" "$setup" "${sql%;}" < /dev/null; done
    done < $queries
  done
}

sha256sum bin/$baseline bin/$candidate > $out/binaries.txt
for round in $(seq 1 $rounds); do locked round_of_all $round; done
echo "discarded starts: $(($(wc -l < $out/discarded.csv) - 1))"
echo "bound done"
