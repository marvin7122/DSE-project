#!/usr/bin/env bash
# E113 diagnosis: the machine code of the probe with its cycle samples, for packed6 and e113-t1 (main with only the
# indexed key write), and pipeline counters of both and e113-f3. Under the build lock.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh; e=$PWD/e113; r=results/e113-diagnosis
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[sparse_duplicates]};" > $e/query.sql
annotate() {
  local v events process
  for v in packed6 e113-t1; do
    perf record -o $e/samples.data -e cycles:u -F 40000 -- bin/$v -readonly db/shapes.duckdb < $e/query.sql > /dev/null 2>&1
    perf annotate -i $e/samples.data --stdio --percent-limit 30 2> $e/annotate.err | cut -c1-170 > $r/annotate-$v.txt || true
    rm -f $e/samples.data
  done
  echo "binary,event,value" > $r/pipeline.csv
  for process in 1 2 3 4 5; do
    for v in $(rotated $process packed6 e113-t1 e113-f3); do
      for events in de_src_op_disp.op_cache,de_src_op_disp.decoder,ls_bad_status2.stli_other,cycles:u ex_ret_brn_misp,ls_not_halted_cyc,de_no_dispatch_per_slot.no_ops_from_frontend,de_no_dispatch_per_slot.backend_stalls; do
        perf stat -x , -o $e/counts.txt -e $events -- bin/$v -readonly db/shapes.duckdb < $e/query.sql > /dev/null 2>&1 || true
        awk -F, -v OFS=, -v label=$v '$1 ~ /^[0-9]/ { print label, $3, $1 }' $e/counts.txt >> $r/pipeline.csv
      done
    done
  done
}
locked annotate
python3 -I - $r/pipeline.csv <<'EOF'
import collections
import csv
import statistics
import sys

counts = collections.defaultdict(list)
for row in csv.DictReader(open(sys.argv[1])):
    counts[(row["event"], row["binary"])].append(float(row["value"]))
for (event, binary), values in sorted(counts.items()):
    print(event, binary, f"{statistics.median(values) / 1e6:,.1f}M")
EOF
wc -l $r/annotate-*.txt; echo "annotated"
