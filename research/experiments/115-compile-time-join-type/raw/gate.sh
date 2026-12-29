#!/usr/bin/env bash
# E115, before the full measurement: build the three forms (e115/v-f1, v-f2, v-f3) and the mutant of form 3 whose semi
# join lists every match (e115/v-mutant); compare results with DuckDB for form 3 and the mutant; record what the probe
# loops compile to, and user-space instructions and cycles of the ten shapes; then the screen, 3 rounds with 1 thread.
set -eu; cd ~/autoresearch/duckdb; source e115/functions.sh; r=results/e115-gate; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }
mkdir -p $r/screen
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)

for form in f1 f2 f3 mutant; do locked build $form $e/v-$form 1; done

compare() {
  local form work
  for form in f3 mutant; do
    work=$(mktemp -d /tmp/e115-compare-XXXX)
    $e/v-f3/duckdb_extension/test/compare_joins.sh $PWD/bin/e115-$form $work > $r/compare-$form.txt 2>&1 || true
    rm -rf $work
    echo "$form: $(grep failures $r/compare-$form.txt), $(grep -c ^ok $r/compare-$form.txt) ok"; grep FAILED $r/compare-$form.txt | head -5 || true
  done
}
locked compare

# For each symbol that holds a match loop: its size in instructions, the calls in it and the comparisons with the value
# of `JoinType::SEMI` (5) on the stack or in a register.
loops() {
  local v
  for v in packed6 e115-f1 e115-f2 e115-f3; do
    echo "== $v"
    objdump -d --no-show-raw-insn -C bin/$v | awk '
      /^[0-9a-f]+ <.*>:$/ { keep = ($0 ~ /list_matches<|PhysicalUnchainedJoin.*::ExecuteInternal|::probe_chunk</); name = $0; sub(/^[0-9a-f]+ /, "", name); if (keep) names[++n] = name; next }
      keep && /^ +[0-9a-f]+:/ { size[name]++; if ($2 == "call") calls[name]++; if ($2 == "cmpb" && $3 ~ /^\$0x5,/) semi[name]++ }
      END { for (i = 1; i <= n; ++i) printf "%5d instructions %3d calls %2d cmpb-0x5 %.230s\n", size[names[i]], calls[names[i]], semi[names[i]], names[i] }'
  done
}
loops > $r/loops.txt

binaries="packed6 packed6-control e115-f1 e115-f2 e115-f3"
count() {
  local shape v
  echo "shape,binary,event,value" > $r/counts.csv
  for shape in "${names[@]}"; do
    echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[$shape]};" > $e/query.sql
    for v in $binaries; do
      perf stat -x , -o $e/counts.txt -e instructions:u,cycles:u -- bin/$v -readonly db/shapes.duckdb < $e/query.sql > /dev/null 2>&1
      awk -F, -v OFS=, -v label=$shape,$v '$1 ~ /^[0-9]/ { print label, $3, $1 }' $e/counts.txt >> $r/counts.csv
    done
  done
}
locked count

screen_round() { # <round>
  local v
  for v in $(turned $1 $binaries); do ./run_shapes_isolated.sh bin/$v $tpch 1 5 $r/screen/shapes-1threads-$v-round$1.csv; done
}
for round in 1 2 3; do locked screen_round $round; done

python3 -I - $r <<'EOF'
import csv
import statistics
import sys

directory = sys.argv[1]
binaries = ["packed6", "packed6-control", "e115-f1", "e115-f2", "e115-f3"]


def read(binary, round_number):
    times = {}
    for row in csv.DictReader(open(f"{directory}/screen/shapes-1threads-{binary}-round{round_number}.csv")):
        if row["repetition"] != "0" and row["unchained"] == "true":
            times.setdefault(row["query"], []).append(1000 * float(row["seconds"]))
    return {query: statistics.median(values) for query, values in times.items()}


counts = {(row["shape"], row["binary"], row["event"]): float(row["value"]) for row in csv.DictReader(open(f"{directory}/counts.csv"))}
rounds = {binary: [read(binary, n) for n in (1, 2, 3)] for binary in binaries}
print("shape | binary | instructions / packed6 | cycles / packed6 | screen: ms | ratio to packed6, paired by round")
for shape in rounds["packed6"][0]:
    for binary in binaries[1:]:
        ratios = [new[shape] / old[shape] for new, old in zip(rounds[binary], rounds["packed6"])]
        relative = [counts[shape, binary, event] / counts[shape, "packed6", event] for event in ("instructions:u", "cycles:u")]
        print(f"{shape:28} {binary:16} {relative[0]:.4f} {relative[1]:.4f} "
              f"{statistics.median(times[shape] for times in rounds[binary]):7.1f} {statistics.median(ratios):.4f}")
EOF
echo "gate done"
