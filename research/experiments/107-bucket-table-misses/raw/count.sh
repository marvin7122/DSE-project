#!/usr/bin/env bash
# E107 part 1, step 1: what the bucket tables of the ten shapes and of TPC-H do, with the default optimizers.
set -u; cd ~/autoresearch/duckdb; source e107/common.sh; o=results/e107/count.txt
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
count_round() {
  for threads in 1 16; do
    for name in "${names[@]}"; do echo "@ $name threads=$threads"
      bin/e107-count -readonly db/shapes.duckdb -c "ATTACH '$tpch' AS tpch (READ_ONLY)" -c "SET threads=$threads; SET unchained_join=true" -c ".output /dev/null" -c "${q[$name]}" 2>&1 | grep -E "^E107|rror"
    done
    for n in $(seq 1 22); do echo "@ tpch$n threads=$threads"
      query=$(bin/packed4 -noheader -list -readonly $tpch -c "SELECT query FROM tpch_queries() WHERE query_nr = $n")
      bin/e107-count -readonly $tpch -c "SET threads=$threads; SET unchained_join=true; SET unchained_aggregate=true" -c ".output /dev/null" -c "${query%;}" 2>&1 | grep -E "^E107|rror"
    done
  done > $o
}
mkdir -p results/e107; locked count_round
