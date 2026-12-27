#!/usr/bin/env bash
# E106: dense_duplicates and dense_skewed for packed4, control and count; 6 rounds per thread count, lock per round.
cd ~/autoresearch/duckdb; rm -f e106/DONE_measure; trap "touch ~/autoresearch/duckdb/e106/DONE_measure" EXIT
r=e106/results; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb; shapes=$HOME/autoresearch/duckdb/db/shapes.duckdb
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
[ ! -e bin/e106-control ] || { echo "error: bin/e106-control exists"; exit 1; }; cp bin/packed4 bin/e106-control
binaries=(packed4 e106-control e106-count)
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
run() { # <binary> <threads> <shape> <output>
  { printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = %s;\nSET unchained_join = true;\n" "$tpch" "$2"
    for repetition in $(seq 0 30); do
      printf '.timer off\n.output\n.print @%s,%s\n.output /dev/null\n.timer on\n%s;\n' "$3" "$repetition" "${q[$3]}"
    done; } | "bin/$1" -readonly "$shapes" 2>&1 | awk -v OFS=, '/^@/ { l = substr($0, 2) } /Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print l, $(i + 1) } /[Ee]rror/ { print > "/dev/stderr" }' >> "$4"
}
{ date --iso-8601=seconds; uname -r; uptime; (cd bin && sha256sum "${binaries[@]}"); } > $r/environment.txt
for threads in 16 1; do for round in 1 2 3 4 5 6; do
  flock 9; until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done
  k=$(( (round - 1) % 3 )); order=("${binaries[@]:$k}" "${binaries[@]:0:$k}")
  echo "start threads=$threads round=$round $(date +%T) order: ${order[*]}"
  for shape in dense_duplicates dense_skewed; do for v in "${order[@]}"; do
    out=$r/$v-${threads}threads-$shape-round$round.csv; echo "shape,repetition,seconds" > $out; run $v $threads $shape $out
    [ "$(wc -l < $out)" = 32 ] || { echo "error: $out"; exit 1; }
  done; done
  ps -eo user:32,pcpu,comm --sort=-pcpu --no-headers | awk -v me="$(id -un)" '$2 > 20 && $1 != me { print "other process:", $0 }'
  flock -u 9; sleep 5
done; done
