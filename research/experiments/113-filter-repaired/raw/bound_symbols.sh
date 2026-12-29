#!/usr/bin/env bash
# E113: which symbol holds the probe of `sparse_duplicates` in the throwaway builds x0 and x1, and its hot instructions.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh; e=$PWD/e113; r=results/e113-diagnosis
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[sparse_duplicates]};" > $e/query.sql
annotate() {
  local v
  for v in e113-x0 e113-x1; do
    perf record -o $e/samples.data -e cycles:u -F 40000 -- bin/$v -readonly db/shapes.duckdb < $e/query.sql > /dev/null 2>&1
    echo "== $v" >> $r/bound-symbols.txt
    perf report -i $e/samples.data --no-children -g none -F overhead,period,symbol --percent-limit 4 2> /dev/null | grep -v "^#" | grep . | cut -c1-200 >> $r/bound-symbols.txt
    perf annotate -i $e/samples.data --stdio --percent-limit 30 2> $e/annotate.err | cut -c1-170 > $r/annotate-$v.txt || true
    rm -f $e/samples.data
  done
}
: > $r/bound-symbols.txt
locked annotate
echo "annotated"
