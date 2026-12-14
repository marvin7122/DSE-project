#!/bin/sh
# Measure the memory traffic of the repeated part alone: run every variant with R and with 3 R repetitions and subtract,
# so that the traffic and the time of the setup cancel out. Argument: the path of `placed_build_bench`.
set -eu
bench=$1
echo "mode,tuples,threads,cpus,read_gigabytes_per_second,write_gigabytes_per_second,read_bytes_per_tuple,written_bytes_per_tuple"
count() {  # mode tuples partitions repetitions cpu-list; prints: read bytes, written bytes, nanoseconds
  # shellcheck disable=SC2086  # the CPU list is split on purpose
  perf stat -a -x, -o perf.tmp -e amd_umc_0/umc_cas_cmd.rd/,amd_umc_1/umc_cas_cmd.rd/ \
    -e amd_umc_0/umc_cas_cmd.wr/,amd_umc_1/umc_cas_cmd.wr/ -e duration_time "$bench" "$1" "$2" "$3" "$4" $5 > /dev/null
  awk -F, '/cas_cmd.rd/ { r += $1 } /cas_cmd.wr/ { w += $1 } /duration_time/ { t = $1 }
    END { printf "%.0f %.0f %.0f", r * 64, w * 64, t }' perf.tmp
}
difference() {
  short=$(count "$1" "$2" "$3" "$4" "$5"); long=$(count "$1" "$2" "$3" $(($4 * 3)) "$5")
  echo "$short $long" | awk -v mode="$1" -v tuples="$2" -v n="$4" -v cpus="$(echo "$5" | tr ' ' '+')" '
    { r = $4 - $1; w = $5 - $2; t = $6 - $3; c = split(cpus, unused, "+"); all = tuples * n * 2
      printf "%s,%s,%d,%s,%.1f,%.1f,%.1f,%.1f\n", mode, tuples, c, cpus, r / t, w / t, r / all, w / all }'
}
one="0" four="0 1 2 3" eight="0 1 2 3 4 5 6 7" split="0 1 2 3 8 9 10 11" sixteen="0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15"
for round in 1 2 3; do
  for cpus in "$one" "$four" "$eight" "$split" "$sixteen"; do
    difference copy 72072000 1 10 "$cpus"
    difference build 720720 256 500 "$cpus"
    difference build 7207200 1024 50 "$cpus"
  done
done
rm -f perf.tmp
