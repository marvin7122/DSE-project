#!/usr/bin/env bash
# E093: count one query of a running DuckDB shell. Usage: counters.sh on|off <directory> <pid of the shell> <label>
# `on` starts `perf stat` on the process and a sampler of its memory; `off` stops both.
mode=$1; d=$2; pid=$3; label=$4
if [ "$mode" = on ]; then
  rm -f $d/ctl $d/ack; mkfifo $d/ctl $d/ack
  grep -E '^(Rss|AnonHugePages):' /proc/$pid/smaps_rollup > $d/$label.before
  perf stat -x, -D -1 --control fifo:$d/ctl,$d/ack -o $d/$label.perf -p $pid \
    -e page-faults,minor-faults,major-faults,cycles:u,cycles:k,instructions:u,dTLB-load-misses,task-clock </dev/null >/dev/null 2>&1 &
  echo $! > $d/perf.pid
  while :; do awk '/^(Rss|AnonHugePages):/ { printf "%s ", $2 } END { print "" }' /proc/$pid/smaps_rollup; sleep 0.05; done </dev/null > $d/$label.smaps 2>/dev/null &
  echo $! > $d/sampler.pid
  exec 3<>$d/ack; echo enable > $d/ctl; read -r -t 10 _ <&3 || echo "error: perf did not answer" >&2
else
  kill "$(cat $d/sampler.pid)"
  exec 3<>$d/ack; echo disable > $d/ctl; read -r -t 10 _ <&3 || echo "error: perf did not answer" >&2
  p=$(cat $d/perf.pid); kill -INT $p; while kill -0 $p 2>/dev/null; do sleep 0.01; done
fi
