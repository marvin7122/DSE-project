# E087: Clang instead of GCC

Status: done, no switch (2026-12-26). The expectation was written before the measurement.

## Question

All measurements use GCC 14.2. Is the extension faster if it and DuckDB are compiled with Clang 18, with the same options (`-O3`, x86-64-v3 for the extension)?

## Hypothesis

- Single joins: -5 to +5 %, in both directions, because the hot loops use explicit SIMD instructions or were written until GCC vectorized them.
- DuckDB itself changes by up to 5 % as well, so the lead over DuckDB changes by at most three percentage points.
- Nothing is switched because of this experiment unless Clang gains at least 5 % on most shapes: users of the extension choose the compiler.

## Result

Medians in ms of the extension (state of E084), 2 rounds with one thread and 3 with 16.

| Shape | 1 thread: GCC | Clang | change | 16 threads: GCC | Clang | change |
|---|---|---|---|---|---|---|
| dense_orders_three_columns | 714 | 584 | -18 % | 100 | 94 | -6 % |
| sparse_duplicates | 494 | 420 | -15 % | 71 | 67 | -6 % |
| sparse_three_columns | 1132 | 982 | -13 % | 153 | 145 | -5 % |
| dense_three_columns | 1259 | 1110 | -12 % | 125 | 127 | +2 % |
| dense_duplicates | 340 | 307 | -10 % | 47 | 44 | -6 % |
| dense_skewed | 294 | 270 | -8 % | 43 | 40 | -7 % |
| sparse_one_column | 544 | 612 | +12 % | 88 | 90 | +2 % |
| sparse_text | 998 | 1076 | +8 % | 155 | 156 | +1 % |
| sparse_ten_percent_match | 658 | 701 | +6 % | 99 | 101 | +2 % |
| sparse_one_null | 552 | 578 | +5 % | 90 | 92 | +2 % |

- TPC-H with 16 threads, joins and aggregation: GCC 922 of 1237 ms (-25.5 %), Clang 889 of 1180 ms (-24.7 %). DuckDB alone is 5 % faster with Clang, and the lead changes by
  less than one percentage point. So the results of the report do not depend on the compiler.
- With one thread, the difference per shape is far larger than the expected 5 %, and it has a pattern: Clang wins for tuples of 32 bytes, for duplicates and for dense keys,
  GCC for sparse keys with tuples of 16 bytes, which use the explicit SIMD code of E079.
- By the rule, nothing is switched: with 16 threads only half of the shapes gain 5 % or more. But GCC leaves 8 to 18 % on six shapes, so the next step is to see
  what Clang does there and to write it into the code.
- Clang 18 needs options for the extension with this standard library: `-D__cpp_concepts=202002L` for `std::expected` and a higher `-fconstexpr-steps`.
- Tests: 286 comparisons with DuckDB's results without a difference.

Raw data: `raw/`.
