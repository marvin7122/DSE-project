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
