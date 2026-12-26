# E086: 32 instead of 16 threads

Status: done (2026-12-26). A measurement of the state of E084 without a change of the code. No expectation was written before it.

## Question

The server has 16 cores with two hardware threads each. All measurements with several threads use 16. How do DuckDB and the extension behave with 32?

## Result

Scale factor 10, medians in ms. TPC-H: 3 rounds of 3 repetitions, "ours" is joins and aggregation. Shapes: 2 rounds of 3.

| Query | DuckDB: 16 | 32 | change | ours: 16 | 32 | change |
|---|---|---|---|---|---|---|
| all 22 TPC-H queries | 1240 | 1121 | -10 % | 909 | 868 | -5 % |
| dense_orders_three_columns | 201 | 178 | -11 % | 99 | 111 | +12 % |
| sparse_ten_percent_match | 148 | 130 | -12 % | 99 | 97 | -2 % |
| sparse_duplicates | 96 | 96 | 0 % | 73 | 78 | +6 % |
| dense_skewed | 82 | 80 | -2 % | 42 | 44 | +5 % |
| sparse_one_column | 163 | 155 | -5 % | 88 | 88 | 0 % |

- DuckDB gains twice as much from the second thread per core. The lead of the extension in TPC-H is 27 % with 16 threads and 23 % with 32. With all hardware
  threads in use, the numbers of the report are therefore too favourable for the extension by about four percentage points.
- A likely reason: the second thread of a core uses the time in which the first one waits for memory, and the extension waits less.
- Six of the ten shapes get 2 to 12 % slower with the extension. Only the extension starts threads of its own for the build, as many as DuckDB has. Whether 16 of them would
  be better is a new idea for the catalogue (60).

Raw data: `raw/`.
