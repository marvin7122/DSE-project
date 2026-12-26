# E088: at most one own build thread per core

Status: kept (2026-12-26). The expectation was written before the measurement.

## Question

With 32 instead of 16 threads on 16 cores, six of ten join shapes get slower with the extension (E086). The extension builds large tables with threads of its own, as many
as DuckDB uses. Is it better to start at most one per core?

## Change (prototype)

The team of the build has at most half as many workers as the processor has hardware threads. A final version would read the number of cores from the system.

## Hypothesis

- With 32 threads, the shapes with a large build side (`dense_orders_three_columns`, `sparse_duplicates`, `sparse_three_columns`) take 3 to 8 % less time.
- With 16 threads nothing changes, because the limit is 16.
- If fewer than three shapes gain more than the variation between the rounds, the change is rejected.

## Result of the prototype

Medians in ms, 4 rounds with 32 threads and 2 with 16.

| Shape, 32 threads | DuckDB | before | after | change |
|---|---|---|---|---|
| dense_orders_three_columns | 177 | 108 | 92 | -15 % |
| dense_skewed | 81 | 44 | 40 | -10 % |
| dense_duplicates | 91 | 47 | 43 | -9 % |
| sparse_duplicates | 98 | 78 | 72 | -8 % |
| sparse_three_columns | 186 | 152 | 140 | -7 % |
| sparse_one_column | 156 | 86 | 84 | -3 % |
| sparse_text | 195 | 156 | 157 | 0 % |
| dense_three_columns | 222 | 127 | 126 | -1 % |

- The 22 TPC-H queries with 32 threads take 955 instead of 993 ms (-4 %; DuckDB 1128). With 16 threads the shapes vary by -5 to +5 %, as between two runs of the same
  binary.
- Two of the three named shapes lie inside of the expected range, and `dense_orders_three_columns` gains more.

## Result of the final version

`make_build_team` reads the number of cores from the system (`core_cpus_list` of every hardware thread) and falls back to the number of hardware threads.

- Shapes with 32 threads (2 rounds): -1 to -13 %, none slower; `dense_orders_three_columns` 93 instead of 107 ms, `sparse_three_columns` 142 instead of 153 ms.
- The 22 TPC-H queries, sums of medians in ms, 3 rounds of 3 repetitions:

| Threads | DuckDB | our joins | change | DuckDB | our joins and aggregation | change |
|---|---|---|---|---|---|---|
| 16 | 1230 | 1039 | -15.5 % | 1241 | 907 | -26.9 % |
| 32 | 1128 | 963 | -14.6 % | 1127 | 846 | -24.9 % |

- With E086, the lead with 32 threads was 22.6 %, so the change wins back about half of what the second thread per core cost.
- Tests: 286 comparisons without a difference, `make daily` 145 of 145, AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer without a report (control 26).

Raw data: `raw/` (prototype) and `raw/final/`.
