# E123: integers stay in the tuple beside the stored row (idea 70), count and bound

## Question

If a join returns a text column of its build side, all of its build columns come from DuckDB's stored row. Which joins
of TPC-H (scale factor 10) and of the ten shapes return an integer column and a non-integer column of the build side,
does the tuple's payload of 64 bits hold both a place of the row and the packed integers, and how much time does it
save to read the integers from the tuple?

Base: E120. Source of the estimate of about -28 % for `dense_three_columns`: E112.

## Method (written before the count and the bound)

Count. A throwaway build prints for every unchained join the join conditions, the build columns of the result with
their types and the bits that their column statistics need (E096: `bit_width` of the number of values plus one for
NULL), the build rows and the rows returned. All 22 TPC-H queries and the ten shapes run once. No timing. It is also
noted whether a later operator drops most rows that a join gathered integer columns for.

Bound. Only if `dense_three_columns` fits. A throwaway change keeps the integers packed in the tuple and only the other
columns in the stored row. Its payload holds the distance of the row's address from a base address and the codes of the
integers; a final design needs a row number or a shorter address. Its results are compared with DuckDB's. Against the
binary of E120 (`packed9`): 7 pairs of starts in alternating order, 3 warm executions per start, 1 and 16 threads, for
`dense_three_columns`, `sparse_three_columns` and every TPC-H query with a join of the count. Reported per query: the
median and the range of the 7 ratios throwaway / baseline, each of the medians of the warm executions of its pair; for
`dense_three_columns` also instructions and cycles of a whole start.

A bound is no decision: no rules for a final measurement, one code layout, nothing of the throwaway is kept.

## Count (server, 2026-12-30, `raw/count.txt`, plans in `raw/plans/`)

Counted with `raw/count.patch`: TPC-H at scale factor 10 and the ten shapes, 16 threads. A build column that DuckDB
compresses to `UHUGEINT` or `UBIGINT` is a short string and counts as not an integer. Key columns come from the probe
side and are not counted. Row bits = bits of a row number for the build rows of this run.

| Query, join | Rows returned | Build rows | Integer columns, bits | Row bits | Sum | Fits in 64 bits |
|---|---:|---:|---|---:|---:|---|
| `dense_three_columns` | 59,986,052 | 2,000,000 | 17 + 6 = 23 | 21 | 44 | yes |
| Q2, supplier | 6,351 | 20,033 | 21 | 15 | 36 | yes |
| Q5, nation in customer | 456,771 | 300,270 | 5 | 19 | 24 | yes |
| Q5, customer in orders | 1,825,856 | 456,771 | 5 | 19 | 24 | yes |
| Q7, lineitem | 117,014 | 1,460,257 | 12 + 24 + 4 = 40 | 21 | 61 | yes |
| Q9, partsupp | 3,261,613 | 435,128 | 17 | 19 | 36 | yes |
| Q10, customer | 1,147,084 | 573,157 | 21 + 21 = 42 | 20 | 62 | yes |
| Q16, part | 1,187,296 | 296,824 | 6 | 19 | 25 | yes |
| Q18, orders | 624 | 624 | 26 + 12 + 26 = 64 | 10 | 74 | no; two of the three do (48) |
| Q21, right anti | 135,716 | 1,522,366 | 26 + 17 = 43 | 21 | 64 | yes, without a bit to spare |
| Q21, right semi | 81,045 | 135,716 | 26 | 18 | 44 | yes |

- All other queries and shapes have no join of ours that returns both kinds. The two joins of Q21 are right joins (another
  operator, which stores the key in the row, too); their bits are those of the same columns in other joins of the count,
  because the count patch does not read statistics for right joins.
- None of these joins needs the wide tuple, except Q18 if all three integers must leave the row. A row address does not
  fit beside the integers (47 bits), so the design needs a row number.
- The three columns of Q7 and the two of Q10 leave at most 24 and 22 bits for the row number: 16 and 4 million rows.
  A design that fixes the columns at plan time needs a way out at `Finalize` when there are more rows.

## Are stored integers gathered for rows that are dropped later? (noted only)

- Q7: the join on lineitem returns 117,014 rows, and the next join keeps 58,365; the stored integers of the dropped half
  are gathered. This is small.
- Q5: 1,825,856 rows carry `n_nationkey` and `n_name` into the next join, which keeps 72,985 (4 %). The integer is a key
  of that join, so it is needed; the string is gathered for 25 times as many rows as use it.
- The other joins above feed an aggregation or a projection without a selective filter in between.
