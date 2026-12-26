# E080: pack several key columns with simpler loops

Status: kept (2026-12-26). The expectation was written before the measurement.

## Question

In the profile of E078, `PackedKeys::add_column` takes 1.7 % of the CPU time of all TPC-H queries: 0.84 points in query 9, 0.65 in query 21, whose
right joins read their single key with the same code, and 0.15 in query 20. This is 8 % of query 9, 9 % of query 21 and 4 % of query 20. The
function subtracts, shifts and compares one number per row. Can it be cheaper?

## Change

- The flag of a row is a mask of 64 bits instead of a byte. A pointer to bytes may refer to any object, so after every store of a flag, the
  compiler had to load the addresses of both arrays again and could not use SIMD.
- Columns with NULL, with a list of rows, and plain ones get their own loop, as in the join on one key (E069). Before, every row asked for the case.

## Hypothesis

- `add_column` takes at most half of its time. Queries 9 and 21 take 3 to 5 % less time, query 20 up to 2 %, the 22 queries together 0.5 to 1 %.
  (Corrected before the build for the measurement was ready: the first version of this text put nearly the whole time into query 9.)
- Inner joins on one key do not run this code and stay the same.

## Result

Scale factor 10, median time in ms. The first table has 4 rounds of 3 repetitions. "Before" is E079, "E078" the version before that.

| Query | Threads | DuckDB | E078 | before | after | change |
|---|---|---|---|---|---|---|
| lineitem and partsupp on two keys | 1 | 3148 | 1392 | 1193 | 1124 | -6 % |
| lineitem and partsupp on two keys | 16 | 279 | 143 | 134 | 130 | -3 % |
| TPC-H query 9 | 1 | 1612 | 950 | 941 | 867 | -8 % |
| TPC-H query 9 | 16 | 168 | 104 | 102 | 98 | -4 % |

- The share of `add_column` in the CPU time of query 9 falls from 7.9 % (E078) to 1.9 % (`raw/profile-q9-*.txt`), so it takes about a quarter of its time.
- Query 21 takes 79 instead of 80 ms and query 20 35 instead of 36 ms. The expected 3 to 5 % for query 21 are not visible: the timer shows whole
  milliseconds for these queries, and the variation is as large.
- The 22 queries together take 1027 instead of 1039 ms (-1.2 %, 3 rounds, 16 threads). Queries without this code vary by as much, so the sum alone would
  not show the gain.
- Inner joins on one key do not change.
- Tests: 194 comparisons with DuckDB's results without a difference, `make daily` 145 of 145.

Raw data: `raw/`.
