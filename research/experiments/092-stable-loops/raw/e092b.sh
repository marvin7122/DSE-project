#!/usr/bin/env bash
# E092, second part: the check of E089 (cores = a8a4cde with step 1 against stable), and the TPC-H run once more,
# because the control of the first run was outside of 0.99 to 1.01.
cd ~/autoresearch/duckdb; rm -f DONE_E092B; trap "touch ~/autoresearch/duckdb/DONE_E092B" EXIT
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
r=results/e092; tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
rsync -ac project-e092/cores-stable/ project-e061/
./build67.sh cores-stable > $r/build-cores-stable.log 2>&1
echo "== cores-stable: $(grep -E '^[0-9]+ failures|^ok: |daily rc|tests passed' $r/build-cores-stable.log | tr '\n' ' ')"
grep -q "^0 failures" $r/build-cores-stable.log && grep -q "^daily rc 0" $r/build-cores-stable.log || exit 1
bash calls.sh bin/cores-stable > $r/calls-cores-stable.txt
quiet shapes-e089
binaries=(cores-stable stable)
for round in 1 2 3 4; do for i in 0 1; do v=${binaries[$(((i + round - 1) % 2))]}
  ./run_shapes.sh bin/$v $tpch 1 3 $r/e089-1threads-$v-round$round.csv
done; done
mkdir -p $r/tpch-second
quiet tpch-second
binaries=(control sink stable aligned)
for round in $(seq 1 16); do for i in 0 1 2 3; do v=${binaries[$(((i + round - 1) % 4))]}
  REPETITIONS=3 QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch 16 $r/tpch-second/both-16threads-$v-round$round.csv
done; done
echo "end $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
