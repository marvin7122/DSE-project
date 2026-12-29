#!/usr/bin/env bash
# E115, the full measurement: e115/v-base (main) and e115/v-final (the committed source). Layout 1 is the plain build,
# packed6 and e115-final; the layouts 2 and 3 of both are built here. The ten shapes for packed6, its copy and three
# layouts of old and of new, 4 rounds with 16 threads and 4 with 1; then all of TPC-H, 16 rounds with 16 threads and 8
# with 1. One lock per build and per round.
set -eu; cd ~/autoresearch/duckdb; source e115/functions.sh; r=results/e115; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }
mkdir -p $r/shapes $r/tpch

locked build final $e/v-final 1
for layout in 2 3; do locked build old$layout $e/v-base $layout; locked build new$layout $e/v-final $layout; done

binaries="packed6 packed6-control e115-final e115-old2 e115-new2 e115-old3 e115-new3"
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum $binaries e115-f3); } > $r/environment.txt

shapes_round() { # <threads> <round>
  local v
  for v in $(turned $2 $binaries); do ./run_shapes_isolated.sh bin/$v $tpch $1 5 $r/shapes/shapes-$1threads-$v-round$2.csv; done
}
tpch_round() { # <threads> <round>
  local v
  for v in $(turned $2 packed6 packed6-control e115-final); do
    QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch $1 $r/tpch/$v-$1threads-round$2.csv
  done
}
for round in 1 2 3 4; do locked shapes_round 16 $round; locked shapes_round 1 $round; done
for round in $(seq 16); do locked tpch_round 16 $round; if ((round % 2 == 0)); then locked tpch_round 1 $((round / 2)); fi; done
echo "full measurement done"
