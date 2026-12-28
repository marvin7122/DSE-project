#!/usr/bin/env bash
# E111, added after the timing: where the user-space samples of one execution lie, for the baseline and C without
# filter writes and tests, one sparse and one dense case. Run under the build lock.
cd ~/autoresearch/duckdb; source e108/common.sh; r=results/e111
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
record_all() {
  local name v
  for name in sparse_one_column dense_duplicates; do
    echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[$name]};" > e111/query.sql
    for v in packed4 e111-neither; do
      perf record -o e111/samples.data -e cycles:u -F 20000 -- bin/$v -readonly db/shapes.duckdb < e111/query.sql > /dev/null 2>&1
      echo "== $name $v"
      # Milliseconds are not known per symbol; the columns are the share of the samples and their number.
      perf report -i e111/samples.data --no-children -n -g none --percent-limit 2 2> /dev/null | grep -v "^#" | grep . | cut -c1-260
      perf report -i e111/samples.data 2> /dev/null | grep -E "^# (Samples|Event count)"
      rm -f e111/samples.data
    done
  done
}
locked record_all > $r/symbols.txt
