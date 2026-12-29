#!/usr/bin/env bash
# E114, after the judged measurement: query 4 with 16 threads again in 12 rounds (outside the rules), then the
# sanitizer comparisons of the final tests.
cd ~/autoresearch/duckdb; trap "touch ~/autoresearch/duckdb/e114/DONE_extra" EXIT
r=e114/q4-repeat; mkdir $r || exit 1
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
binaries=(packed6 packed6-control e114-f1 e114-base2 e114-f2 e114-base3 e114-f3); n=${#binaries[@]}
for round in $(seq 12); do
  k=$(( (round - 1) % n )); order=("${binaries[@]:$k}" "${binaries[@]:0:$k}")
  flock 9; until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done
  for v in "${order[@]}"; do QUERIES=tpch4 REPETITIONS=5 ./run_total.sh bin/$v $tpch 16 $r/$v-16threads-round$round.csv > /dev/null || echo "error: $v"; done
  flock -u 9; sleep 5
done
exec 9>&-
python3 -I e114/evaluate.py $r > e114/q4-repeat.txt
mv e114/sanitizers e114/sanitizers-third
sed 's/e109/e114/g; s/E109/E114/g; s/e114-tsan/e114-tsan2/g' e109/tsan.sh > e114/tsan2.sh
sed 's#^sed .s/e109/e114/g.*$#true#; s#^bash e114/tsan.sh#bash e114/tsan2.sh#' e114/checks.sh > e114/checks-final.sh
bash e114/checks-final.sh i tsan > e114/checks-final2.log 2>&1
