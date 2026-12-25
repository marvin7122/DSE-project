# E065: hand the matches of the DuckDB extension to DuckDB without a copy

Status: rejected (2026-12-25). The hypothesis was written before the measurement.

## Observation

In an unrecorded trial with 8 million build rows, the lead over DuckDB's join shrank with the matches per key: with one thread 15 % for
unique keys and 16 % for 4 rows per key, but -3 % for 16 rows per key; with 16 threads -14 % for 16 rows per key. The operator appends every match to two
`std::vector`s and then copies row number and row address into the vectors of DuckDB, element by element.

## Change

The two match lists have the element types of DuckDB's vectors, so the output chunk refers to them directly. The lists keep their size
between chunks, so that storing a match needs one capacity check instead of two calls of `push_back`.

## Hypothesis

With 16 rows per key, the query takes at least 5 % less time with one thread, and at least 3 % less with 16 threads. With unique keys
it changes by less than 3 %, and so does the sum of the 22 TPC-H queries. All results stay the same.

## Result (`run_matches.sh`, `raw/`, median in ms; 9 runs with 16 threads, 3 with one)

| Build rows per key | Threads | DuckDB's join | Before | After |
|---|---|---|---|---|
| 1 | 1 | 1496 | 1254 | 1260 |
| 4 | 1 | 794 | 664 | 679 |
| 16 | 1 | 579 | 438 | 445 |
| 1 | 16 | 160 | 185 | 185 |
| 4 | 16 | 118 | 120 | 116 |
| 16 | 16 | 69 | 57 | 58 |

- Refuted: with one thread the change costs 1 to 2 % for 4 and 16 rows per key; with 16 threads there is no difference beyond the
  noise. The code was restored (`rejected.patch`).
- The observation of the trial does not hold for these tables: with 16 rows per key, the unchained join is 24 % faster than DuckDB's
  with one thread and 17 % faster with 16. The trial used other tables and was not recorded.
- The extension loses only for unique keys with 16 threads (+16 %). E064 and E066 examine that case.
