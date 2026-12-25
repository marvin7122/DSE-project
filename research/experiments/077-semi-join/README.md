# E077: semi joins

Status: kept (2026-12-25). The expectation was written before the implementation (2026-12-25).

## Question

DuckDB still computes semi joins with its own table: probe rows are returned once if the build side has their key (`EXISTS`, `IN`). In a profile
with 16 threads (`raw/profiles/`), they take 162 of 1398 ms CPU time in TPC-H query 20 and 33 of 383 ms in query 22.

## Change

A semi join asks only whether a key exists, so duplicates of the build side do not matter: the bucket table keeps one tuple per key instead of
refusing duplicates, and the dense table reads only its bitmap. The unchained table remains for the rare build sides that neither table takes.

## Hypothesis

With 16 threads and scale factor 10, query 20 takes 10 to 20 % less time and query 22 up to 5 % less. A semi join of lineitem with filtered
orders alone takes at least 40 % less time than with DuckDB's join. Inner joins do not change.

## Result (`raw/`, scale factor 10, medians in ms; "before" is the version of E076)

| Query | Threads | DuckDB's join | Before | Now | Now against DuckDB |
|---|---|---|---|---|---|
| semi join of lineitem with urgent orders | 1 | 507 | 498 | 271 | -47 % |
| semi join of lineitem with urgent orders | 16 | 56 | 57 | 34 | -40 % |
| TPC-H query 20 | 16 | 38 | 37 | 36 | -5 % |
| TPC-H query 22 | 16 | 32 | 33 | 28 | -12 % |
| 22 TPC-H queries | 16 | 1206 | 1091 | 1052 | -12.8 % |

- Confirmed for the semi join alone (at least 40 %, with 16 threads just reached).
- Refuted for query 20: 3 % instead of 10 to 20 %. The reason is not examined.
- Query 22 gains more than predicted (15 %).
- Not as expected: with one thread, the inner joins of lineitem with orders take 4 % more time (345 to 360 and 346 to 360 ms). E078 measures them
  again.
