# E061: faster build and scan filters for the DuckDB extension

Status: answered, all three changes kept (2026-12-23). The sections up to "Changes and hypotheses" were written before the
measurements. Step C2 of `planning/plan.md`.

## Starting point (E062, first version)

At scale factor 10, the unchained join makes the 22 TPC-H queries 12 % slower with one thread and 20 % slower with 16 threads. Without
DuckDB's filters in the scan of the probe side (`disabled_optimizers = 'join_filter_pushdown'`, `raw/nofilter/`), the difference is 1 %
with one thread and 13 % with 16 threads. So the missing filters explain the difference with one thread, and the build phase is the
suspect for most of the rest: Q9 takes 334 instead of 172 ms and orders-lineitem 289 instead of 174 ms.

## Changes and hypotheses

- **A, blocks:** every thread collects its build tuples in blocks of 4'096 tuples, and the workers partition these blocks directly. Before,
  they grew one array per thread and copied all arrays into one. Expected: orders-lineitem with 16 threads at least 15 % faster.
- **B, tuples of 16 bytes:** the build tuple holds only the key and the row address, without the 16 unused bytes of the paper's tuple.
  Expected: orders-lineitem with 16 threads at least another 15 % faster, and part-lineitem with one thread at least 5 % faster.
- **C, filters:** the join sends the key range and DuckDB's Bloom filter of the build keys to the scan of the probe side, by the same
  rules as DuckDB's join. Expected: the 22 TPC-H queries with one thread are at most 3 % slower than with DuckDB's join.

## Results of A and B (`raw/build/`, scale factor 10, medians in milliseconds)

| Query | Threads | DuckDB's join | First version | A | A and B |
|---|---|---|---|---|---|
| orders-lineitem | 1 | 1738 | 1658 | 1452 | 1222 |
| part-lineitem | 1 | 2130 | 1891 | 1877 | 1698 |
| Q9 | 1 | 1585 | 1900 | 1693 | 1473 |
| Q14 | 1 | 327 | 328 | 281 | 272 |
| orders-lineitem | 16 | 174 | 317 | 233 | 186 |
| part-lineitem | 16 | 161 | 219 | 209 | 180 |
| Q9 | 16 | 170 | 343 | 250 | 217 |
| Q14 | 16 | 37 | 50 | 51 | 50 |

- A confirmed: orders-lineitem with 16 threads is 26 % faster (expected: at least 15 %).
- B confirmed: another 20 % (expected: at least 15 %), and part-lineitem with one thread 10 % (expected: at least 5 %).

The binaries ran in turn, in three rounds. The runs with one thread have three measured values, the runs with 16 threads 15.

## Result of C (`raw/filters/`, sum of the medians of the 22 TPC-H queries)

| Scale factor | Threads | First version against DuckDB's join | With A, B and C |
|---|---|---|---|
| 1 | 1 | +13 % | -1 % |
| 1 | 16 | +11 % | -7 % |
| 10 | 1 | +12 % | -3 % |
| 10 | 16 | +20 % | -3 % |

C confirmed: with one thread at scale factor 10, the queries are 3 % faster than with DuckDB's join (expected: at most 3 % slower).
The first version and the current one were measured in separate runs, each against DuckDB's join in the same run.

## Checks

`compare_joins.sh`: 76 of 76 comparisons equal, in the release build and in a build with AddressSanitizer,
UndefinedBehaviorSanitizer and DuckDB's internal checks.
