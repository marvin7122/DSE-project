#!/usr/bin/env bash
# E093, part A, the causal check: (a) and (c) of `sink` with the default allocator settings of glibc and with memory that
# glibc keeps (`GLIBC_TUNABLES` in the environment of the measured process), 6 rounds of times and 1 of counters. Then
# the system calls and the places of the page faults of (a).
cd ~/autoresearch/duckdb; rm -f DONE_E093X; trap "touch ~/autoresearch/duckdb/DONE_E093X" EXIT
r=results/e093/x; mkdir -p $r
source <(sed -n '/^quiet()/,/^run() {/p' e093/part-a.sh | head -n -1)
source <(sed -n '/^run() {/,/^}/p' e093/part-a.sh)
keep=glibc.malloc.mmap_threshold=33554432:glibc.malloc.trim_threshold=4294967296
tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh); target=dense_orders_three_columns
runs=(a:default a:keep c:default c:keep)
quiet times
for round in 1 2 3 4 5 6 7; do for i in 0 1 2 3; do
  x=${runs[$(((i + round - 1) % 4))]}; a=${x%:*}; s=${x#*:}; t=; [ $s = keep ] && t=$keep
  if [ $round = 7 ]; then d=$r/counters-$a-$s; mkdir -p $d; GLIBC_TUNABLES=$t run $a sink $d/times.csv $d; rm -f $d/ctl $d/ack $d/*.pid
  else GLIBC_TUNABLES=$t run $a sink $r/$a-$s-round$round.csv ""; fi
done; echo "round $round done $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; done
statements a "" > $r/a.sql
strace -f -qq -e trace=mmap,munmap,brk,madvise,mprotect,execve -o $r/strace-a.txt bin/sink -readonly db/shapes.duckdb < $r/a.sql > /dev/null 2>&1
perf record -q -e page-faults -c 16 --call-graph=dwarf -o $r/faults.data bin/sink -readonly db/shapes.duckdb < $r/a.sql > /dev/null 2>&1
perf report -i $r/faults.data --no-children --stdio -F overhead,symbol -G 2>/dev/null | sed 's/duckdb:://g' | cut -c1-220 | head -90 > $r/faults.txt
rm -f $r/faults.data
echo "strace lines $(wc -l < $r/strace-a.txt)"
