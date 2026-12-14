#!/bin/sh
# Compare time and memory traffic of the parallel build before (ref) and after (cand) the change, on CPUs 0 to 7.
# As in experiment 012, every value is the difference of a run with 3 R and a run with R repetitions, so that the setup
# cancels out. Arguments: the paths of `placed_build_bench` of both versions.
set -eu
echo "version,tuples,ns_per_tuple,read_bytes_per_tuple,written_bytes_per_tuple"
count() {  # bench tuples partitions repetitions; prints: read bytes, written bytes, nanoseconds
  perf stat -a -x, -o perf.tmp -e amd_umc_0/umc_cas_cmd.rd/,amd_umc_1/umc_cas_cmd.rd/ \
    -e amd_umc_0/umc_cas_cmd.wr/,amd_umc_1/umc_cas_cmd.wr/ -e duration_time "$1" build "$2" "$3" "$4" 0 1 2 3 4 5 6 7 > /dev/null
  awk -F, '/cas_cmd.rd/ { r += $1 } /cas_cmd.wr/ { w += $1 } /duration_time/ { t = $1 }
    END { printf "%.0f %.0f %.0f", r * 64, w * 64, t }' perf.tmp
}
difference() {  # version bench tuples partitions repetitions
  short=$(count "$2" "$3" "$4" "$5"); long=$(count "$2" "$3" "$4" $(($5 * 3)))
  echo "$short $long" | awk -v version="$1" -v tuples="$3" -v n="$5" '{ all = tuples * n * 2
    printf "%s,%s,%.3f,%.1f,%.1f\n", version, tuples, ($6 - $3) / all, ($4 - $1) / all, ($5 - $2) / all }'
}
for round in 1 2 3 4 5; do
  for size in "720720 256 500" "7207200 1024 50" "72072000 4096 4"; do
    # shellcheck disable=SC2086  # the size is split on purpose
    { difference ref "$1" $size; difference cand "$2" $size; }
  done
done
rm -f perf.tmp
