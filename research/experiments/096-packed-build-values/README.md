# E096: several build values packed into one 64-bit word

Status: kept; all six rules hold. The question, the bound, the expectations and the rules were written before the implementation and the
first measurement.

## Question

A build tuple with two or three build columns takes 32 bytes: the key and 8 bytes per value. `sparse_three_columns` takes 1085 ms with one thread against 513 ms with
one column. If the column statistics show that the values fit, can they be stored in one 64-bit word, each as the distance from its smallest value, so that the tuple
takes 16 bytes? Then a bucket holds four tuples instead of two, and half the memory is cleared, copied and read. E095 found that clearing the 458 MiB of tuples is
the extra cost of `dense_orders_three_columns` with 16 threads.

## Bound (counted before the implementation)

A measurement build of the source of E095, not committed, printed for every unchained join of the ten shapes and the 22 TPC-H queries (scale factor 10, 16 threads)
the tuple width, the number of build rows and the smallest and largest value of every value column (`raw/count.txt`).

- TPC-H runs 46 unchained joins with 24,448,277 build rows. 4 of them have a tuple of 32 bytes, with 1,893,713 rows (7.7 %): one in query 3, two in query 8 and one
  in query 11. By the values found, all 4 fit into 64 bits, and the base columns that they come from have small enough ranges as well.
- The other joins hold at most one value (16 bytes already) or store rows (strings, or more than three columns). Rows are not part of this experiment.
- Shapes: only `dense_orders_three_columns` would get a smaller tuple (26 bits for `o_totalprice`, 21 for `o_custkey`, 1 for `o_shippriority`, 15 million build
  rows). The values of `sparse_three_columns` need 23, 25 and 26 bits, 74 together, so it keeps its tuple of 32 bytes. `dense_three_columns` stores rows because of
  its string column.

So rule (a) can only be met by its second part, `dense_orders_three_columns` with 16 threads.

## Change

- The range of a build column comes from DuckDB's statistics of the table column behind it, found by following column references through the plan below the build side.
  An integer expression without statistics takes the range of its type. Everything else is unknown, and then the join stays as before.
- A value takes `bit_width(largest - smallest + 1)` bits: one code per value and one for NULL, so no NULL marker is needed. Floating-point columns are not packed.
- The tuple is packed if the join has two or three value columns and their bits add up to at most 64. The decision is made once per join, from types and statistics.
- Every value is checked against its range while it is packed. A value outside of it ends the query with an error, so wrong statistics cannot give a wrong result.

One variant, `packed`: the values are unpacked once per output chunk, column by column.

## Expectations (written before the measurement)

| | `packed` against `blocks` |
|---|---|
| `dense_orders_three_columns`, 1 thread | 587 ms to 500-550 ms (6 to 15 % less) |
| `dense_orders_three_columns`, 16 threads | 103 ms to 90-98 ms (5 to 13 % less) |
| all other shapes (their tuples do not change) | within 1 % |
| TPC-H ratio, 1 and 16 threads | 0.995 to 1.005 |
| peak memory of `dense_orders_three_columns` | 200 to 400 MiB below the 1012 MiB |
| peak memory of TPC-H query 9 (no join changes) | within 1 % |

## Rules (fixed before the first measurement)

Compared are `packed`, `blocks` (current main) and `control` (a copy of `blocks`), shapes with the isolated script, 6 rounds, the order rotated, 1 and 16 threads.

- (a) With 1 thread `sparse_three_columns` is at least 5 % faster than `blocks`, or `dense_orders_three_columns` with 16 threads is at least 5 % faster.
- (b) With 1 thread no shape loses more than 2 %, or more than the control differs on that shape.
- (c) With 16 threads no shape loses more than 3 %, with the same exception.
- (d) The TPC-H ratio to `blocks` is at most 1.01 with 16 threads (16 rounds, `REPETITIONS=3`, rotated, valid if the control is within 0.99 to 1.01, one repeat if
  not) and with 1 thread (4 rounds).
- (e) The peak memory of `dense_orders_three_columns` and of TPC-H query 9 rises by at most 3 %.
- (f) All comparisons with DuckDB and all sanitizers are clean.

## Results (server, 2026-12-27, `raw/results/`)

The binary of the variant is `packed2`. Shapes: isolated script, 6 rounds, rotated. Times are medians of `blocks` in ms, the other columns the change against it.

| Shape | 1 thread: `blocks` | control | packed | 16 threads: `blocks` | control | packed |
|---|---:|---:|---:|---:|---:|---:|
| sparse_one_column | 511.5 | -0.3 % | +0.1 % | 89.0 | +1.1 % | -0.6 % |
| sparse_one_null | 520.5 | -0.1 % | +0.2 % | 91.5 | +0.0 % | +0.5 % |
| sparse_three_columns | 1083.0 | +0.0 % | +0.2 % | 146.0 | +2.1 % | +0.7 % |
| sparse_text | 978.5 | +0.0 % | +0.0 % | 157.5 | -0.3 % | +0.0 % |
| sparse_ten_percent_match | 649.5 | +0.1 % | +0.2 % | 100.0 | +0.0 % | +0.0 % |
| sparse_duplicates | 417.0 | +0.2 % | +0.0 % | 71.5 | -1.4 % | +0.0 % |
| dense_duplicates | 301.5 | -0.3 % | +1.0 % | 45.5 | +0.0 % | +1.1 % |
| dense_skewed | 258.5 | +0.2 % | +0.4 % | 42.0 | -2.4 % | -1.2 % |
| dense_three_columns | 1237.5 | -0.2 % | -0.3 % | 127.5 | -2.0 % | -2.0 % |
| dense_orders_three_columns | 586.0 | -0.1 % | **-6.0 %** | 101.0 | +0.0 % | **-33.2 %** |

| TPC-H ratio to `blocks` | control: median (rounds) | packed: median (rounds) |
|---|---|---|
| 16 threads, 16 rounds (valid) | 0.9989 (0.919 to 1.064) | 0.9869 (0.881 to 1.038) |
| 1 thread, 4 rounds | 1.0026 (0.999 to 1.007) | 0.9979 (0.990 to 1.002) |

| Peak memory, median of 5 | `blocks` | control | packed |
|---|---:|---:|---:|
| dense_orders_three_columns | 1011 MiB | -0.0 % | 685 MiB, -32.3 % |
| TPC-H query 9 | 1267 MiB | +0.0 % | -0.0 % |

## Verdict

| Rule | Result |
|---|---|
| (a) 5 % on one of the two shapes | holds: `dense_orders_three_columns`, 16 threads, -33.2 % (`sparse_three_columns` cannot pack) |
| (b) 1 thread, no shape loses 2 % | holds: at most +1.0 % |
| (c) 16 threads, no shape loses 3 % | holds: at most +1.1 % |
| (d) TPC-H at most 1.01 | holds: 0.987 and 0.998 |
| (e) peak memory at most +3 % | holds: -32.3 % and -0.0 % |
| (f) comparisons and sanitizers | holds for the final source, after the correction below |

The TPC-H rounds with 16 threads spread from 0.88 to 1.06, so 0.987 is no evidence of a gain on TPC-H; only the four joins of the count could gain.

## Why 16 threads gain more than expected

Expected were 5 to 13 %, measured are 33 %: the expectation was wrong. Phase times of `dense_orders_three_columns` with 16 threads, 5 processes of 5 executions per
binary, both with the timers of E095 (`raw/phases.sh`, `raw/results/phases/`), medians in ms (range of the 5 processes):

| Phase | `blocks` | packed |
|---|---:|---:|
| collect (first `Sink` to `Finalize`) | 24.7 (24.1-24.8) | 10.7 (10.4-11.6) |
| CPU time in `Sink`, all threads | 305.2 (294.0-312.0) | 97.0 (93.0-110.3) |
| build (`Finalize`), of which the table | 46.9, 45.1 | 23.8, 23.1 |
| probe (end of `Finalize` to destroy) | 28.5 (27.0-30.0) | 31.5 (30.0-31.9) |

Collect and build take 37 ms less, the probe about 3 ms more (it unpacks the values). The absolute saving of the whole query is about the same with 1 thread (35 ms)
and with 16 (33.5 ms), although 16 threads do the other work several times faster. So the saved work does not get faster with more threads. Memory bandwidth and the
clearing of fresh pages (E095) would explain this, and both halve with the size of the tuples, but no hardware counter was read, so this is an interpretation.

## Statistics that do not describe the data

The review of the code asked whether a kept plan of a prepared statement can run with ranges older than the data.

**Prepared statements: not reproduced.** `raw/repro.cpp.txt` prepares with the client API, executes, inserts and updates outside of the old range (same connection and a
second one, tables and Parquet files), and executes again; `EXPLAIN ANALYZE`, prepared before the change, shows the replaced operator. Every result equals the one of
a new query and of DuckDB without our operators, with the source of main and with this one (`raw/repro-main.txt`, `raw/repro-packed4.txt`). The reason is in DuckDB
2.0.1: `ClientContext::PrepareInternal` turns a client API `Prepare` into a `PREPARE` statement, and `Optimizer::Optimize` sets `always_require_rebind` for every
prepared plan that scans data and reads a database. Parquet files without any table were replanned too. So no `ClientContextState` hook was added. This relies on that
rule of DuckDB; `duckdb_extension/test/changes.txt` fails if it changes.

**A change in the same query: a bug of this experiment, fixed.** `WITH changed AS (INSERT ... RETURNING ...) SELECT ... JOIN` reads rows that the statistics at planning
time do not describe. DuckDB skips its statistics propagation for such a plan (`CTEContainsDML`), so main has no problem: the ranges of the join keys and of the dense
aggregation come from that propagation and are then missing. `column_ranges.cpp` reads the statistics of the scan itself and did not know this. With `packed2` the
query ended with the error of the check in `Sink`. Now `choose_range_source` takes only type ranges for such a plan. Uncommitted rows of the own transaction are no
problem: DuckDB gives no statistics for a table that has them (tested).

The check in `Sink` stays as the last guard. The measured binary is `packed2`; the final source differs from it only in how a plan is made, not in the operator or
its loops, so the measurement still holds.

After the measurement, the lint run of the commit gate required two changes: `PackedLayout::try_create` iterates with `std::views::zip` (planning time only), and the
round-trip test is split into two functions.

## Checks of the final source

- Comparisons with DuckDB (`compare_joins.sh`): 0 failures, 362 ok. The changing queries are 18 of them.
- `make daily` on the server: 154 of 154 tests passed.
- ASan and UBSan: 0 failures, 362 ok. TSan: 0 failures, 0 reports (the control run reports, as it must).
