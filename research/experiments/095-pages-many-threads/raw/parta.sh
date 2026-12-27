#!/usr/bin/env bash
# E095 part A: `dense_orders_three_columns` with 16 threads, shape alone in its process, `sink` against `blocks`.
cd ~/autoresearch/duckdb; rm -f DONE_E095A; trap "touch ~/autoresearch/duckdb/DONE_E095A" EXIT
r=results/e095/a; rm -rf $r; mkdir -p $r/plain $r/timers $r/perf $r/umc $r/strace; tpch=~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 20; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
name=dense_orders_three_columns
statements() {
  printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = 16;\n" "$tpch"
  for repetition in 0 1 2 3 4 5; do for setting in true false; do
    printf '.timer off\nSET unchained_join = %s;\n.output\n.print @%s,%s,%s\n.output /dev/null\n.timer on\n%s;\n.timer off\n.output\n' "$setting" "$name" "$setting" "$repetition" "${q[$name]}"
  done; done
}
counters() { cat /proc/vmstat | grep -E '^(compact_|thp_fault|thp_split|pgfault)'; awk '$1 == "TLB:" { for (i = 2; i <= NF; ++i) if ($i ~ /^[0-9]+$/) s += $i; print "tlb_shootdowns", s }' /proc/interrupts; }
pair() { if (($1 % 2)); then echo "sink blocks"; else echo "blocks sink"; fi; }
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; sha256sum bin/{sink,blocks} e095/{sink,blocks}-timers; } > $r/environment.txt

quiet plain
for p in $(seq 1 10); do for v in $(pair $p); do
  counters > $r/before
  statements | /usr/bin/time -o $r/plain/$v-$p.time -f "faults %R ctx_voluntary %w ctx_involuntary %c user %U sys %S maxrss %M" bin/$v -readonly db/shapes.duckdb > $r/plain/$v-$p.out 2>&1
  counters > $r/after
  join $r/before $r/after | awk '{ print $1, $3 - $2 }' > $r/plain/$v-$p.system
done; done
rm $r/before $r/after

quiet timers
for p in $(seq 1 10); do for v in $(pair $p); do
  statements | e095/$v-timers -readonly db/shapes.duckdb > $r/timers/$v-$p.out 2>&1
done; done

quiet perf
for p in $(seq 1 10); do for v in $(pair $p); do
  statements | perf record -q -k CLOCK_MONOTONIC -F 20000 -e cycles:u,cycles:k,faults,context-switches,ls_any_fills_from_sys.dram_io_all -o $r/perf/data e095/$v-timers -readonly db/shapes.duckdb > $r/perf/$v-$p.out 2>&1
  perf script -i $r/perf/data -F time,event,period 2>/dev/null | gzip -1 > $r/perf/$v-$p.samples.gz
  rm $r/perf/data
done; done

quiet umc
for p in $(seq 1 5); do for v in $(pair $p); do
  python3 -c 'import time; print(time.clock_gettime_ns(time.CLOCK_MONOTONIC))' > $r/umc/$v-$p.start
  statements | perf stat -a -I 5 -x, -o $r/umc/$v-$p.csv -e amd_umc_0/umc_cas_cmd.rd/,amd_umc_0/umc_cas_cmd.wr/,amd_umc_1/umc_cas_cmd.rd/,amd_umc_1/umc_cas_cmd.wr/ -- e095/$v-timers -readonly db/shapes.duckdb > $r/umc/$v-$p.out 2>&1
done; done

quiet strace
for v in sink blocks; do
  statements | strace -f --seccomp-bpf -ttt -T -e trace=mmap,munmap,madvise,brk,mprotect -o $r/strace/$v.strace bin/$v -readonly db/shapes.duckdb > $r/strace/$v.out 2>&1
done
echo "end $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"
