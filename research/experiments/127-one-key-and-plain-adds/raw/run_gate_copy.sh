#!/usr/bin/env bash
# Measure queries for the per-query gate (research/PROTOCOL.md, "Per-query gate"); bench/query_gate.cpp judges them.
#
#   run_gate.sh <plan.csv> <queries.tsv> <output directory> <layouts|each> <baseline shell> <candidate shell>...
#
#   plan.csv     lines `threads,query,rounds,executions,measure`
#   queries.tsv  lines `name<tab>database<tab>SQL`, optionally `<tab>statements` that run once before the timing
#   layouts      each round starts the baseline and one candidate, the candidates taking turns (code layouts)
#   each         each round starts the baseline and every candidate
#
# Every start is one DuckDB process with one cold execution and then the counted ones, timed in microseconds. The
# starts of a round of a query follow each other, and their order rotates and turns around. A start during which other
# processes used more processor time than the limit below is discarded, recorded and repeated; after 20 repetitions the
# run stops with an error. One hold of the build lock per round and thread count. With QUERY_GATE=<bench/query_gate>
# in the environment, queries without a verdict get more rounds, up to the caps QUERY_GATE_CAPS="<1 thread> <more>"
# (default "100 400"); <output>/plan.csv is the plan that was carried out.
set -euo pipefail
(($# >= 6)) || { echo "usage: $0 <plan> <queries> <output> <layouts|each> <baseline> <candidate>..." >&2; exit 2; }
plan=$1; queries=$2; output=$3; mode=$4; baseline=$5; shift 5; candidates=("$@")
[[ $mode == layouts || $mode == each ]] || { echo "error: mode $mode" >&2; exit 2; }
[ ! -e "$output" ] || { echo "error: $output exists" >&2; exit 2; }
mkdir -p "$output"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
echo "threads,query,round,binary,execution,microseconds" > "$output/times.csv"
echo "threads,query,round,binary,cycles" > "$output/cycles.csv"
echo "threads,query,round,binary,other_ms,wall_ms" > "$output/discarded.csv"

declare -A sql database setup rounds executions
while IFS=$'\t' read -r name file text once; do database[$name]=$file; sql[$name]=$text; setup[$name]=$once; done < "$queries"
# read_plan <file>: take the rounds and executions of every query from the plan.
keys=()
declare -A done_rounds
read_plan() {
  local threads name count repetitions rest
  keys=()
  while IFS=, read -r threads name count repetitions rest; do
    [ -n "${sql[$name]:-}" ] || { echo "error: the plan names the unknown query $name" >&2; exit 2; }
    keys+=("$threads $name"); rounds[$threads $name]=$count; executions[$threads $name]=$repetitions
    : "${done_rounds[$threads $name]:=0}"
  done < <(tail -n +2 "$1")
}
cp "$plan" "$output/plan.csv"
read_plan "$output/plan.csv"

ticks_per_second=$(getconf CLK_TCK)
# Print the processor time that all processes together have used, in milliseconds.
busy_milliseconds() {
  local label user nice system idle iowait irq softirq steal rest
  read -r label user nice system idle iowait irq softirq steal rest < /proc/stat
  echo $(((user + nice + system + irq + softirq + steal) * 1000 / ticks_per_second))
}

# Wait until less than 3 % of the processors' time is used over 1 second; give up after 30 minutes.
wait_until_quiet() {
  local before after attempt
  for attempt in $(seq 1 164); do
    before=$(busy_milliseconds); sleep 1; after=$(busy_milliseconds)
    ((after - before >= 30 * $(nproc))) || return 0
    sleep 10
  done
  echo "error: the machine does not become quiet" >&2; return 1
}

# start <threads> <query> <round> <binary>: run one start until it is not disturbed, and append its times and cycles.
start() {
  local threads=$1 name=$2 round=$3 binary=$4 label=${4##*/} attempt repetition before began busy wall task other limit
  if [ ! -e "$work/$name-$threads.sql" ]; then
    { printf '.mode csv\n.headers off\nSET threads = %s;\nSET unchained_join = true;\nSET unchained_aggregate = true;\n' "$threads"
      [ "$threads" = 1 ] || echo "SET pin_threads = 'on';"
      [ -z "${setup[$name]}" ] || echo "${setup[$name]}"
      echo "SELECT 'MARK', epoch_us(now());"
      for ((repetition = 0; repetition <= ${executions[$threads $name]}; ++repetition)); do
        printf ".output /dev/null\n%s;\n.output\nSELECT 'MARK', epoch_us(now());\n" "${sql[$name]%;}"
      done
    } > "$work/$name-$threads.sql"
  fi
  for attempt in $(seq 1 20); do
    before=$(busy_milliseconds); began=$(date +%s%N)
    perf stat -x ';' -o "$work/counts" -e task-clock,cycles -- "$binary" -readonly "${database[$name]}" \
      < "$work/$name-$threads.sql" > "$work/marks" 2> "$work/errors"
    busy=$(($(busy_milliseconds) - before)); wall=$((($(date +%s%N) - began) / 1000000))
    ! grep -q "Error" "$work/errors" || { echo "error: $name with $label: $(head -3 "$work/errors")" >&2; return 1; }
    task=$(awk -F';' '$3 ~ /^task-clock/ { printf "%d", $1 }' "$work/counts")
    other=$((busy - task))
    # What other processes may use during one start, the same for every binary: 150 ms, or a twentieth of one
    # processor over a long start.
    limit=$((wall / 20 > 150 ? wall / 20 : 150))
    ((other > limit)) || break
    echo "$threads,$name,$round,$label,$other,$wall" >> "$output/discarded.csv"
    ((attempt < 20)) || { echo "error: other processes keep computing during $name" >&2; return 1; }
    sleep 1
  done
  awk -F, -v OFS=, -v prefix="$threads,$name,$round,$label" -v expected="${executions[$threads $name]}" '
    /^"?MARK"?,/ { gsub(/\r/, ""); if (++marks > 2) print prefix, marks - 2, $2 - last; last = $2 }
    END { if (marks != expected + 2) { print "error: " marks " marks for " prefix > "/dev/stderr"; exit 1 } }
  ' "$work/marks" >> "$output/times.csv"
  awk -F';' -v prefix="$threads,$name,$round,$label" '$3 ~ /^cycles/ { print prefix "," $1 }' "$work/counts" >> "$output/cycles.csv"
}

# run_round <threads>: start the next round of every query that still needs rounds.
run_round() {
  local threads=$1 round key name binaries order shift_by i
  for key in "${keys[@]}"; do
    [ "${key% *}" = "$threads" ] && ((${done_rounds[$key]} < ${rounds[$key]})) || continue
    name=${key#* }; round=$((${done_rounds[$key]} + 1))
    if [ "$mode" = layouts ]; then
      binaries=("$baseline" "${candidates[(round - 1) % ${#candidates[@]}]}" ${COPY:+"$COPY"})
    else
      binaries=("$baseline" "${candidates[@]}")
    fi
    shift_by=$((((round - 1) / 2) % ${#binaries[@]}))
    order=("${binaries[@]:shift_by}" "${binaries[@]:0:shift_by}")
    for ((i = 0; i < ${#order[@]}; ++i)); do
      # In every second round the order is turned around.
      start "$threads" "$name" "$round" "${order[(round % 2 == 1) ? i : ${#order[@]} - 1 - i]}"
    done
  done
}

# Print the thread counts that have a query with rounds to go.
open_thread_counts() {
  local key
  for key in "${keys[@]}"; do ((${done_rounds[$key]} >= ${rounds[$key]})) || echo "${key% *}"; done | sort -nu
}

# Measure all rounds of the plan, one hold of the build lock per round and thread count.
measure() {
  local threads key counts
  while counts=$(open_thread_counts); [ -n "$counts" ]; do
    for threads in $counts; do
      (
        flock 9
        wait_until_quiet
        echo "start threads $threads $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
        run_round "$threads"
        echo "end threads $threads $(date +%T) discarded $(($(wc -l < "$output/discarded.csv") - 1))"
      ) 9>> "$HOME/autoresearch/dse-build/build.lock"
      for key in "${keys[@]}"; do
        [ "${key% *}" != "$threads" ] || ((${done_rounds[$key]} >= ${rounds[$key]})) || done_rounds[$key]=$((${done_rounds[$key]} + 1))
      done
      sleep 5
    done
  done
}

measure
# With a judging tool, queries without a verdict get more rounds, up to the caps.
read -r single_thread_cap many_threads_cap <<< "${QUERY_GATE_CAPS:-100 400}"
while [ -n "${QUERY_GATE:-}" ]; do
  "$QUERY_GATE" more "$output/times.csv" "$output/cycles.csv" "$output/plan.csv" "$single_thread_cap" "$many_threads_cap" "${baseline##*/}" \
    "${candidates[@]##*/}" > "$work/plan.csv"
  ! cmp -s "$work/plan.csv" "$output/plan.csv" || break
  cp "$work/plan.csv" "$output/plan.csv"
  read_plan "$output/plan.csv"
  echo "more rounds: $(diff <(sort "$plan") <(sort "$output/plan.csv") | grep -c '^>') queries differ from the first plan"
  measure
done
{ echo "binary,discarded_starts"; tail -n +2 "$output/discarded.csv" | cut -d, -f4 | sort | uniq -c | awk '{ print $2 "," $1 }'; } > "$output/discarded-per-binary.csv"
cat "$output/discarded-per-binary.csv"
echo "gate measurement done"
