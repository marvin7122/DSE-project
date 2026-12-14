#!/bin/sh
# Run every variant of experiment 012 on the server. Argument: the path of `placed_build_bench`.
# Output: one CSV row per variant; the traffic covers the whole process, the setup included.
set -eu
bench=$1
echo "mode,tuples,cpus,threads,ns_per_tuple,seconds,read_gigabytes_per_second,write_gigabytes_per_second"
measure() {  # mode tuples partitions repetitions cpu-list
  label=$(echo "$5" | tr ' ' '+')
  # shellcheck disable=SC2086  # the CPU list is split on purpose
  perf stat -a -x, -o perf.tmp -e amd_umc_0/umc_cas_cmd.rd/,amd_umc_1/umc_cas_cmd.rd/ \
    -e amd_umc_0/umc_cas_cmd.wr/,amd_umc_1/umc_cas_cmd.wr/ -e duration_time "$bench" "$1" "$2" "$3" "$4" $5 > row.tmp
  awk -F, -v row="$(cat row.tmp)" -v tuples="$2" -v cpus="$label" '
    /cas_cmd.rd/ { read += $1 } /cas_cmd.wr/ { written += $1 } /duration_time/ { nanoseconds = $1 }
    END { split(row, f, ","); printf "%s,%s,%s,%s,%s,%s,%.1f,%.1f\n", f[1], tuples, cpus, f[2], f[3], f[4],
          read * 64 / nanoseconds, written * 64 / nanoseconds }' perf.tmp
}
one="0" two="0 1" four="0 1 2 3" eight="0 1 2 3 4 5 6 7" split="0 1 2 3 8 9 10 11" sixteen="0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15"
split_four="0 1 8 9"
for round in 1 2 3; do
  for cpus in "$one" "$two" "$four" "$split_four" "$eight" "$split" "$sixteen"; do
    measure copy 72072000 1 20 "$cpus"
    measure build 720720 256 1500 "$cpus"
    measure build 7207200 1024 100 "$cpus"
  done
done
rm -f perf.tmp row.tmp
