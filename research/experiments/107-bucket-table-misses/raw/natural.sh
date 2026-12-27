#!/usr/bin/env bash
# E107 part 1, step 2: which plans with the default optimizers send all probe rows to our table. Build side of 500,000
# rows, probe side of 32 million rows of which one in ten match (case 08: 500,000 rows match).
set -u; cd ~/autoresearch/duckdb; source e107/common.sh; o=results/e107/natural.txt
p=a_p500000 b=a_b500000 k=k_p503316 kb=k_b503316
declare -A s=(
  [01_plain]="SELECT sum(p.v), sum(b.v) FROM $p p JOIN $b b ON p.tenth = b.k"
  [02_two_key_columns]="SELECT sum(p.v), sum(b.v) FROM $k p JOIN $kb b ON p.tenth1 = b.k1 AND p.tenth2 = b.k2"
  [03_computed_key]="SELECT sum(p.v), sum(b.v) FROM (SELECT xor(xor(tenth, v), v) AS x, v FROM $p) p JOIN $b b ON p.x = b.k"
  [04_key_is_group_column]="SELECT sum(p.v), sum(b.v) FROM (SELECT tenth, v FROM $p GROUP BY tenth, v) p JOIN $b b ON p.tenth = b.k"
  [05_key_is_aggregate]="SELECT sum(p.v), sum(b.v) FROM (SELECT min(tenth) AS x, v FROM $p GROUP BY v) p JOIN $b b ON p.x = b.k"
  [06_key_from_left_join]="SELECT sum(p.v), sum(b.v) FROM (SELECT r.tenth AS x, l.v FROM $p l LEFT JOIN $p r ON l.v = r.v) p JOIN $b b ON p.x = b.k"
  [07_key_from_inner_join]="SELECT sum(p.v), sum(b.v) FROM $p p JOIN range(32000000) r(i) ON p.v = r.i JOIN $b b ON p.tenth = b.k"
  [08_probe_is_table_function]="SELECT sum(b.v) FROM (SELECT (hash(i + 1234567) >> 1)::BIGINT AS x FROM range(32000000) r(i)) p JOIN $b b ON p.x = b.k"
  [09_window_in_probe]="SELECT sum(p.v), sum(b.v) FROM (SELECT tenth, v, max(v) OVER (PARTITION BY v % 8) AS m FROM $p) p JOIN $b b ON p.tenth = b.k"
  [10_semi_join]="SELECT sum(p.v) FROM $p p SEMI JOIN $b b ON p.tenth = b.k"
  [11_anti_join]="SELECT sum(p.v) FROM $p p ANTI JOIN $b b ON p.tenth = b.k"
  [12_left_join]="SELECT sum(p.v), sum(b.v) FROM $p p LEFT JOIN $b b ON p.tenth = b.k"
  [13_not_exists_small_outer]="SELECT sum(b.v) FROM $b b WHERE NOT EXISTS (SELECT 1 FROM $p p WHERE p.tenth = b.k)"
  [14_exists_small_outer]="SELECT sum(b.v) FROM $b b WHERE EXISTS (SELECT 1 FROM $p p WHERE p.tenth = b.k)"
  [15_materialized_cte]="WITH c AS MATERIALIZED (SELECT tenth, v FROM $p) SELECT sum(p.v), sum(b.v) FROM c p JOIN $b b ON p.tenth = b.k"
  [16_large_build]="SELECT sum(p.v), sum(b.v) FROM a_p8053064 p JOIN a_b8053064 b ON p.tenth = b.k"
)
natural_round() {
  for name in $(printf '%s\n' "${!s[@]}" | sort); do
    echo "@ $name"; echo "query: ${s[$name]}"
    bin/e107-count -readonly $database -c "SET threads=16; SET unchained_join=true" -c ".output /dev/null" -c "${s[$name]}" 2>&1 | grep -E "^E107|rror"
    bin/e107-count -readonly $database -c "SET unchained_join=true" -c "EXPLAIN ${s[$name]}" 2>&1 | grep -oE "UNCHAINED[A-Z_ ]*|HASH_JOIN|Join Type: [A-Z_ ]+|Dynamic Filters|optional[^│]*" | sort | uniq -c
  done > $o
}
mkdir -p results/e107; locked natural_round
