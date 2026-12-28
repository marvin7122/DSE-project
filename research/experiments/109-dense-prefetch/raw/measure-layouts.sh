#!/usr/bin/env bash
# E109: the ten join shapes for packed5 and e109-runend in 3 code layouts, 4 rounds with 16 threads and 4 with 1 thread. The
# build lock is held for one round of all binaries, then released for 5 seconds. The order rotates and turns around.
cd ~/autoresearch/duckdb; rm -f e109/DONE_shapes; trap "touch ~/autoresearch/duckdb/e109/DONE_shapes" EXIT
r=e109/layouts; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r/shapes; tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
binaries=(packed5 e109-runend e109-old2 e109-new2 e109-old3 e109-new3)
order() { # <round>: rounds 1 and 2 are forward and backward, rounds 3 and 4 the same from the middle
  local list=("${binaries[@]}") out=() i start=$(( ($1 - 1) / 2 * 3 ))
  for ((i = 0; i < 6; ++i)); do out+=("${list[$(((i + start) % 6))]}"); done
  if (($1 % 2 == 0)); then local reversed=(); for ((i = 5; i >= 0; --i)); do reversed+=("${out[$i]}"); done; out=("${reversed[@]}"); fi
  echo "${out[@]}"
}
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum "${binaries[@]}"); } > $r/environment.txt
for threads in 16 1; do for round in 1 2 3 4; do
  flock 9; until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done
  echo "start threads=$threads round=$round $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg) order: $(order $round)"
  for v in $(order $round); do ./run_shapes_isolated.sh bin/$v $tpch $threads 5 $r/shapes/shapes-${threads}threads-$v-round$round.csv; done
  ps -eo user:32,pcpu,comm --sort=-pcpu --no-headers | awk -v me="$(id -un)" '$2 > 20 && $1 != me { print "other process:", $0 }'
  echo "end threads=$threads round=$round $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; flock -u 9; sleep 5
done; done
