# E100: cheaper unpacking of packed values (idea 64)

Status: in progress. The question, the expectations and the rules were written before the implementation and the first measurement.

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
