# E074: no bitmap for keys without gaps

Status: kept (2026-12-25). The expectation was written before the implementation.

## Question

At scale factor 1 with one thread, the joins with customer and part still take 12 to 29 % longer than with DuckDB's array. In a profile of
the join with part, the lookup takes 39 % of the time, DuckDB's 20 %. Every number between the smallest and the largest key of these tables is a
key, so the rank of a key is its distance from the smallest key, and the bitmap is not needed.

## Hypothesis

If the keys have no gaps, a lookup without the bitmap makes part-lineitem at scale factor 1 with one thread at least 10 % faster and at
most 5 % slower than DuckDB's array. The joins with orders do not change, because the order keys have gaps.

## Result (`raw/`, scale factor 1, 45 runs, medians in ms, resolution 1 ms)

| Query | Threads | DuckDB's join | Before | Now |
|---|---|---|---|---|
| customer-orders | 1 | 7 | 9 | 8 |
| part-lineitem | 1 | 25 | 30 | 25 |
| orders-lineitem | 1 | 116 | 41 | 41 |
| customer-orders | 16 | 4 | 4 | 3 |
| part-lineitem | 16 | 7 | 6 | 5 |
| orders-lineitem | 16 | 21 | 10 | 10 |

Confirmed: part-lineitem takes 17 % less time and as long as with DuckDB's array. Customer-orders remains 1 ms slower with one thread.

## E067 to E074 together (`raw/final/`, medians in ms; "before" is the version of E064)

| Query | Data | Threads | DuckDB's join | Before | Now | Now against DuckDB |
|---|---|---|---|---|---|---|
| customer-orders | SF 1 | 1 | 8 | 21 | 8 | 0 % |
| part-lineitem | SF 1 | 1 | 25 | 81 | 26 | +4 % |
| orders-lineitem | SF 1 | 1 | 115 | 122 | 41 | -64 % |
| filtered orders-lineitem | SF 1 | 1 | 61 | 61 | 30 | -51 % |
| customer-orders | SF 1 | 16 | 4 | 7 | 3 | -25 % |
| part-lineitem | SF 1 | 16 | 7 | 11 | 5 | -29 % |
| orders-lineitem | SF 1 | 16 | 22 | 16 | 9 | -59 % |
| filtered orders-lineitem | SF 1 | 16 | 18 | 8 | 6 | -67 % |
| customer-orders | SF 10 | 1 | 517 | 319 | 67 | -87 % |
| part-lineitem | SF 10 | 1 | 2076 | 1355 | 229 | -89 % |
| orders-lineitem | SF 10 | 1 | 1752 | 1225 | 344 | -80 % |
| filtered orders-lineitem | SF 10 | 1 | 1043 | 851 | 348 | -67 % |
| customer-orders | SF 10 | 16 | 51 | 31 | 12 | -76 % |
| part-lineitem | SF 10 | 16 | 165 | 114 | 25 | -85 % |
| orders-lineitem | SF 10 | 16 | 174 | 163 | 55 | -68 % |
| filtered orders-lineitem | SF 10 | 16 | 106 | 95 | 44 | -58 % |
| 22 TPC-H queries | SF 10 | 1 | 11138 | - | 10338 | -7.2 % |
| 22 TPC-H queries | SF 10 | 16 | 1200 | 1160 | 1073 | -10.6 % |

The ten join shapes of `../070-several-columns-in-tuple/run_shapes.sh`:

| Join | 16 threads: DuckDB | Before | Now | 1 thread: DuckDB | Before | Now |
|---|---|---|---|---|---|---|
| sparse keys, one column | 161 | 143 | 96 | 1544 | 1084 | 693 |
| sparse keys, one column with one NULL | 162 | 202 | 98 | 1562 | 1294 | 704 |
| sparse keys, three columns | 195 | 210 | 147 | 1932 | 1529 | 1003 |
| sparse keys, text | 200 | 217 | 164 | 1910 | 1509 | 1102 |
| sparse keys, 10 % of the probe rows match | 148 | 110 | 106 | 1298 | 730 | 776 |
| sparse duplicates | 95 | 66 | 70 | 762 | 472 | 471 |
| dense duplicates | 102 | 69 | 44 | 765 | 479 | 319 |
| dense keys, skewed probe side | 88 | 62 | 46 | 702 | 404 | 279 |
| dense keys (part), three columns | 228 | 248 | 126 | 2854 | 2361 | 1256 |
| dense keys (orders), three columns | 202 | 198 | 100 | 1977 | 1424 | 680 |

Remaining losses:

- TPC-H query 21 takes 6 % longer than with DuckDB's join with 16 threads (92 against 87 ms) and 4 % with one. In a profile, both versions spend their time in the joins that
  DuckDB keeps, so the reason is open. Query 17 is 1 ms (3 %) slower.
- With one thread and few matches for sparse keys, the join takes 6 % longer than before (776 against 730 ms, one round); it is
  still 40 % faster than DuckDB's join.

The library alone (`raw/library-join/`, `join_bench`, 5 alternating rounds): the times of the unchained join before and after E067 to E074 differ
by at most 1.0 %, so the new function that passes on the whole build tuple costs nothing.
