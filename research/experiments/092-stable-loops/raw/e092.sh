#!/usr/bin/env bash
# E092: hot loops independent of unrelated code. `sink` (baseline) and `text` (sink with the patch of E091) exist.
cd ~/autoresearch/duckdb; rm -f DONE_E092 DONE_E092_BUILD; trap "touch ~/autoresearch/duckdb/DONE_E092_BUILD ~/autoresearch/duckdb/DONE_E092" EXIT
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
r=results/e092; rm -rf $r; mkdir -p $r
for v in stable stable-text aligned aligned-text; do
  rsync -ac project-e092/$v/ project-e061/
  ./build67.sh $v > $r/build-$v.log 2>&1
  echo "== $v: $(grep -E '^[0-9]+ failures|^ok: |daily rc|tests passed' $r/build-$v.log | tr '\n' ' ') warnings on always_inline: $(grep -c 'always_inline' build_ext.log)"
  grep -q "^0 failures" $r/build-$v.log && grep -q "^daily rc 0" $r/build-$v.log || exit 1
done
for v in sink text stable stable-text aligned aligned-text; do echo "== $v"; bash calls.sh bin/$v > $r/calls-$v.txt; wc -l < $r/calls-$v.txt; done
touch DONE_E092_BUILD
{ date --iso-8601=seconds; uname -r; g++ --version | head -1; uptime; } > $r/environment.txt
tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
quiet shapes-1
binaries=(sink text stable stable-text aligned aligned-text)
for round in 1 2 3 4; do for i in 0 1 2 3 4 5; do v=${binaries[$(((i + round - 1) % 6))]}
  ./run_shapes.sh bin/$v $tpch 1 3 $r/shapes-1threads-$v-round$round.csv
done; done
quiet shapes-16
binaries=(sink stable aligned)
for round in 1 2 3 4; do for i in 0 1 2; do v=${binaries[$(((i + round - 1) % 3))]}
  ./run_shapes.sh bin/$v $tpch 16 3 $r/shapes-16threads-$v-round$round.csv
done; done
cp bin/sink bin/control
quiet tpch
binaries=(control sink stable aligned)
for round in $(seq 1 16); do for i in 0 1 2 3; do v=${binaries[$(((i + round - 1) % 4))]}
  REPETITIONS=3 QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch 16 $r/both-16threads-$v-round$round.csv
done; done
echo "end $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
