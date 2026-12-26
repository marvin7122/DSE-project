# E090: one check of the capacity per chunk in the build

Status: kept (2026-12-26). The expectation was written before the measurement.

## Question

`Sink` appends the keys of a chunk one by one to a list and then the tuples one by one to the current block, with a check of the capacity for each. In the profile of
`dense_orders_three_columns` with one thread, the function takes 10.8 % of the time with GCC and 2.5 % with Clang, where parts of it can be in other functions
(`../089-match-lists/raw/profile-gcc-and-clang.txt`). Does it help to set the length once per chunk?

## Change

The list of keys always has the length of a chunk, and a counter says how many keys it holds. The block of tuples grows once per chunk, and the loop writes into it.

## Hypothesis (scale factor 10 data)

- `dense_orders_three_columns`, one thread: 3 to 8 % less time; with 16 threads 0 to 5 %.
- Shapes with a small build side and TPC-H: at most 2 % less, which cannot be told from the variation.
- If `dense_orders_three_columns` gains less than the variation between the rounds, the change is rejected.

## Result

Medians in ms of the extension. Before is the state with E089, so this change was only measured on top of E089.

| `dense_orders_three_columns` | DuckDB | before | after | change | rounds before | rounds after |
|---|---|---|---|---|---|---|
| 1 thread, first run (3 rounds) | 2032 | 696 | 675 | -3 % | 694 to 700 | 670 to 682 |
| 1 thread, second run (4 rounds) | 2019 | 714 | 675 | -5 % | 703 to 716 | 672 to 704 |
| 16 threads (4 rounds) | 202 | 99 | 98 | -1 % | | |

The gain with one thread, 21 and 39 ms, is larger than the range between the rounds of the binary before (6 and 13 ms).

Ratios of the TPC-H sums after/before, paired by round (joins and aggregation). The limit of 1.01 was fixed before each run.

| Run | median | min | max |
|---|---|---|---|
| 16 threads, 8 rounds | 1.007 | 0.933 | 1.079 |
| 16 threads, 16 rounds | 0.995 | 0.940 | 1.083 |
| 1 thread, 4 rounds | 1.000 | 0.992 | 1.004 |

The control of the last two rows, a copy of one binary measured against it, gave 0.992 and 0.997 (`../089-match-lists/README.md`).

Compared with the hypothesis:

- `dense_orders_three_columns` with one thread gains 3 to 5 %, at the lower end of the expected 3 to 8 %. With 16 threads it gains 1 %, inside of the expected 0 to 5 %.
- TPC-H does not change by an amount that these runs can show, and `dense_three_columns`, with a small build side, changes by at most 1 %, as expected.
- `sparse_one_null` with one thread is 4 to 8 % lower after the change. This is not counted: the shape has two levels, about 525 to 545 ms and 565 to 585 ms per round,
  and both binaries reach both.
- The user instructions of one TPC-H run with one thread do not change (141.24 billion before, 141.25 billion after).

## Tests

Tests of the final version (E089 and E090): 286 comparisons with DuckDB's results without a difference, `make daily` 145 of 145, AddressSanitizer and
UndefinedBehaviorSanitizer 286 comparisons without a report, ThreadSanitizer 286 comparisons without a report (control with a removed lock: 31 reports).

Raw data: `raw/` (first run), `raw/rerun/` and `raw/final-test/`.
