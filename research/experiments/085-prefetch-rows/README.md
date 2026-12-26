# E085: request the stored build rows before they are read

Status: rejected (2026-12-26), no effect. The expectation was written before the measurement.

## Question

Build columns that do not fit into the tuple, such as text, lie in rows of DuckDB's row format, and the tuple holds the address of the row. In the profile with one
thread (`raw/profile-before.txt`), DuckDB's function that reads the rows takes 52 % of the time of the join with three columns of part and 25 % with a text
column. The first column that is read takes most of it, which fits a cache miss per row. The table requests its buckets in advance (E072), but nobody requests
the rows. Does a prefetch for all rows of a chunk help?

## Change

`gather_rows` requests the first and the last byte of every row before DuckDB reads the first column.

## Hypothesis (scale factor 10)

- Shapes with a text column (`sparse_text`, `dense_three_columns`): 0 to 15 % less time with one thread, less with 16. The loop that reads a column is short, so
  the processor already overlaps some of the misses by itself; this limits the gain.
- Joins without stored rows do not run this code. TPC-H: at most 1 % less time; query 10 stores text.
- If the two shapes gain less than the variation between the rounds, the change is rejected.

## Result

Median time in ms; 3 rounds with one thread, 4 with 16.

| Shape | 1 thread: before | after | 16 threads: before | after |
|---|---|---|---|---|
| sparse_text | 982 | 1008 | 155 | 155 |
| dense_three_columns | 1257 | 1270 | 128 | 128 |

- Both shapes with stored rows take 0 to 3 % more time with one thread and the same with 16. The other shapes do not run this code and change by -2 to +4 %.
- The 22 TPC-H queries take 1039 instead of 1010 ms, within the usual variation; query 10, which stores text, 74 instead of 75 ms.
- A likely reason, not measured: the loop that reads a column is so short that the processor already works on many rows, and so on many misses, at the same time.
  The requests then only add instructions. The remedy for this cost is fewer rows in memory (ideas 16 and 17 of the catalogue), not earlier requests.
- By the rule above, the change is rejected; it is kept as `change.patch`. Tests: 286 comparisons without a difference, `make daily` 145 of 145.

Raw data: `raw/`.
