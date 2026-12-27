# E100: cheaper unpacking of packed values (idea 64)

Status: not kept by the fixed rules; the source is unchanged and the change is in `raw/e100.patch`. Rule (b) fails on one shape by 0.02 points (`sparse_text`, 1
thread, +2.02 % against at most 2 %), which does not run the changed code. All other rules hold. The question, the expectations and the rules were written before the
implementation and the first measurement.

## Question

Since E096 two or three build values share one 64-bit word, and the probe unpacks them per output chunk (`read_packed_values`). E098 found 11.5 % of the cycles of
`dense_orders_three_columns` in this function with 16 threads and 17 % with one, and 4 % and 6 % in `write_packed_values`. The reading loop builds a
`std::optional` per value, keeps it on the stack and branches on it. Can both loops be made cheap: one loop for the values without a branch, which the compiler
vectorizes, a second loop for NULL only if the column holds NULL at all (counted while packing), and the choice of the type outside of the loops?

## Method

At most three variants. The assembly of the reading loop is checked for vector instructions. Measurement as in E096: baseline `bin/packed4` (the current
source) and a copy of it as control, rounds rotated, 6 rounds for shapes, TPC-H 16 rounds with 16 threads (valid if the control is within 0.99 to 1.01, one
repeat if not) and 4 rounds with 1 thread, peak memory with `/usr/bin/time`.

## Expectations

| | against `packed4` |
|---|---|
| `dense_orders_three_columns`, 1 thread | 8 to 15 % less time |
| `dense_orders_three_columns`, 16 threads | 4 to 10 % less |
| other shapes (they do not pack) | unchanged |
| TPC-H, 1 and 16 threads | 0.995 to 1.005 |
| peak memory | unchanged |

## Rules (fixed before the first measurement)

- (a) `dense_orders_three_columns` gains at least 5 % with 1 thread or with 16 threads and loses with neither.
- (b) No other shape loses more than 2 % with 1 thread or 3 % with 16 threads, or more than the control differs.
- (c) The TPC-H ratio to the baseline is at most 1.01 with 1 and with 16 threads.
- (d) The peak memory rises by at most 3 %.
- (e) All comparisons with DuckDB, the daily gate, and the runs with the address, undefined-behaviour and thread sanitizers are clean.

## Change (one variant, `unpack`; `raw/e100.patch`)

- `PackedColumn::decode_values` writes all values of a column in one loop without a branch; GCC compiles it to AVX2 instructions (`vpsrlq`, `vpand`, `vpaddq` in
  `read_packed_values`).
- NULL is a second loop that runs only if a build tuple holds NULL in that column. `write_packed_values` returns this, and `Combine` collects it, so no statistics
  are needed.
- `write_packed_values` has no `std::optional` and no range check per value: it keeps the largest distance from the smallest value and checks it once. Columns that
  cannot hold NULL have a loop without the validity test.
- The type is chosen once per column and chunk, as before.

## Results (server, 2026-12-27, `raw/results/`, `raw/results/summary.txt`)

Shapes: isolated script, 6 rounds, rotated, medians of `packed4` in ms and the change against it.

| Shape | 1 thread: `packed4` | control | `unpack` | 16 threads: `packed4` | control | `unpack` |
|---|---:|---:|---:|---:|---:|---:|
| sparse_one_column | 512.0 | -0.1 % | +0.1 % | 88.5 | +0.6 % | +0.6 % |
| sparse_one_null | 521.0 | -0.2 % | +0.1 % | 91.5 | -0.5 % | -0.5 % |
| sparse_three_columns | 1085.5 | -0.3 % | +0.0 % | 148.5 | -0.3 % | -2.0 % |
| sparse_text | 966.0 | +0.8 % | **+2.0 %** | 157.0 | +0.0 % | +0.3 % |
| sparse_ten_percent_match | 650.5 | +0.1 % | -0.1 % | 99.0 | +0.0 % | +0.5 % |
| sparse_duplicates | 417.0 | -0.1 % | -0.1 % | 70.5 | -2.1 % | +0.7 % |
| dense_duplicates | 303.5 | -0.3 % | -1.0 % | 45.0 | -1.1 % | +1.1 % |
| dense_skewed | 261.5 | -0.8 % | -1.3 % | 41.0 | +2.4 % | +2.4 % |
| dense_three_columns | 1247.0 | -0.9 % | -0.6 % | 125.0 | -0.4 % | +0.8 % |
| dense_orders_three_columns | 551.0 | -0.3 % | **-17.8 %** | 67.0 | -1.5 % | **-8.2 %** |

| TPC-H ratio to `packed4`, median (min to max of the rounds) | control | `unpack` |
|---|---|---|
| 16 threads, 16 rounds (valid) | 1.0043 (0.907 to 1.035) | 0.9989 (0.863 to 1.083) |
| 1 thread, 4 rounds | 0.9998 (0.998 to 1.005) | 0.9998 (0.993 to 1.011) |

| Peak memory, median of 5 | `packed4` | control | `unpack` |
|---|---:|---:|---:|
| dense_orders_three_columns | 685 MiB | +0.1 % | +0.2 % |
| TPC-H query 9 | 1267 MiB | +0.0 % | +0.0 % |

## Checks of the change

Comparisons with DuckDB: 0 failures, 368 ok, with new cases for packed columns without NULL, with NULL in one of two columns and with a single NULL. The daily gate:
156 of 156 tests, with new tests that decode 100 words for every integer type and the ends of 64 bits. Address and undefined-behaviour sanitizers: 0 failures, 368 ok.
Thread sanitizer: 368 ok, 0 reports (the control without the lock reports 29).

## Verdict

| Rule | Result |
|---|---|
| (a) 5 % on `dense_orders_three_columns`, no loss | holds: -17.8 % (1 thread), -8.2 % (16 threads) |
| (b) no other shape loses 2 % (1 thread), 3 % (16 threads) | **fails**: `sparse_text`, 1 thread, 966.0 to 985.5 ms = +2.02 % (control +0.8 %); 16 threads holds, at most +2.4 % (control +2.4 %) |
| (c) TPC-H at most 1.01 | holds: 0.999 and 1.000 |
| (d) peak memory at most +3 % | holds |
| (e) comparisons and sanitizers | holds |

By the rules fixed before the measurement the source is not changed.

About the failing shape (an observation, not part of the rule): `sparse_text` has a text column, so it stores rows and never runs the packing or unpacking code. With
the operators of the extension switched off the same shape is 1.8 % slower in this binary as well (1861 to 1894 ms; control 1859), so the difference looks like the
placement of code in the binary (E092, E093). The rounds of `unpack` scatter from 960 to 1019 ms. A new decision needs a new measurement with a rule fixed before it.

## Against the expectations

With 1 thread the shape gains more than expected (17.8 % against 8 to 15 %), with 16 threads as expected (8.2 %).

## Method notes

The lock was held per block of 6 rounds (shapes) or 16 and 4 rounds (TPC-H), so no other work ran between the compared variants. Between the blocks the measurement
waited for up to 80 minutes for other agents.
