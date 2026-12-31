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

## Bound (server, 2026-12-31, `raw/bound/`)

The throwaway (`raw/throwaway.patch`, one code layout) keeps up to three integer columns, at most 42 bits together, in
the payload of a `NarrowTuple` below a row number, and only the other columns in the stored row. A row number is a
segment of up to 2048 rows that follow each other in memory and the place in it; a small table holds the address of
every segment. It changes inner joins only, so the right joins of Q21 keep their code.

Checks: 410 comparisons with DuckDB ok, 0 failed (`raw/compare-tail.txt`); the results of all measured queries equal
DuckDB's with 1 and 16 threads; a build of the same source that prints a line at plan time shows the new path in Q2,
Q5 (two joins), Q7, Q9, Q10, Q16, Q18 and `dense_three_columns`, and not in `sparse_three_columns` and Q21
(`raw/check-results.txt`). That printing build fails 26 of the comparisons, only because they read stderr with the
results.

Ratio throwaway / `packed9`, 7 pairs of starts, each the median of 3 warm executions; times are medians of `packed9`:

| Query | 1 thread: ms | median (range) | 16 threads: ms | median (range) |
|---|---:|---|---:|---|
| `dense_three_columns` | 1234.8 | 0.753 (0.748 to 0.756) | 125.3 | 0.738 (0.715 to 0.750) |
| Q2 | 34.0 | 0.996 (0.992 to 1.025) | 11.9 | 0.935 (0.916 to 1.106) |
| Q5 | 275.7 | 1.006 (0.999 to 1.017) | 36.0 | 1.118 (0.991 to 1.219) |
| Q7 | 319.6 | 0.993 (0.973 to 1.000) | 43.5 | 0.944 (0.742 to 1.117) |
| Q9 | 644.8 | 0.990 (0.978 to 0.996) | 83.1 | 1.018 (0.928 to 1.076) |
| Q10 | 599.1 | 0.994 (0.992 to 1.013) | 77.8 | 1.048 (0.916 to 1.074) |
| Q16 | 170.7 | 1.001 (0.993 to 1.013) | 44.6 | 0.945 (0.804 to 1.073) |
| Q18 | 492.6 | 0.998 (0.996 to 1.003) | 69.1 | 1.021 (0.994 to 1.086) |
| `sparse_three_columns` (unchanged path) | 1083.7 | 1.002 (0.997 to 1.004) | 143.2 | 0.990 (0.920 to 1.041) |
| Q21 (unchanged path) | 714.5 | 1.014 (0.990 to 1.038) | 81.0 | 1.042 (0.904 to 1.147) |

`dense_three_columns`, whole start (with the cold execution and loading): instructions 0.976 and 0.975, cycles 0.767
(0.764 to 0.777) and 0.767 (0.754 to 0.792) with 1 and 16 threads.

## What the bound says

- `dense_three_columns` takes 25 % less time with 1 thread and 26 % less with 16 (E112 expected about 28 %). Nearly
  the same instructions take 23 % fewer cycles, which fits fewer misses on stored rows; misses were not counted.
- No TPC-H query gains more than 1 % with 1 thread. With 16 threads the unchanged queries spread from 0.90 to 1.15, so
  these 7 pairs resolve neither a gain nor a loss there; Q5 (1.118) is the one to watch.
- Not done: no other code layout, no peak memory, no sanitizers, no right joins, no NULL case beyond the comparisons.
  The rounds alternated with the measurements of another experiment under the build lock; one
  start was discarded.
