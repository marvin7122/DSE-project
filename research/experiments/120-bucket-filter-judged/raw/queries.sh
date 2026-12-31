#!/usr/bin/env bash
# E120: write e120/queries.tsv, the 88 queries of E113's stage 1: the cases of e108/common.sh, the ten shapes and TPC-H
# Q9 and Q20. A case is named <columns>-<buckets>-<rows>-<match>; the threads are a column of the plan.
set -euo pipefail
cd ~/autoresearch/duckdb
source e108/common.sh
{ cases | while read -r columns buckets rows match threads; do
    [ "$threads" != 1 ] || printf '%s\t%s\t%s\t\n' "$columns-$buckets-$rows-$match" "$database" \
      "$(query "$columns" "$rows" "$match")"
  done
  cat e117/shapes.tsv
  grep -P '^tpch(9|20)\t' e117/tpch.tsv
} > e120/queries.tsv
echo "queries: $(wc -l < e120/queries.tsv) (expected 44)"
