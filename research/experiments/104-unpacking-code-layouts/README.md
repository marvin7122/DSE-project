# E104: is the cheaper unpacking a gain once the placement of the code is averaged out?

Status: kept, all rules hold. The design, the rules and the meaning of the outcomes were written before the first timing.

## Question

E100 was not kept: `sparse_text` with 1 thread was 2.02 % slower, over a limit of 2 %. That shape does not run the changed code, and the same binary was 1.8 % slower
there with our operators switched off, so the placement of the code in the binary (E092, E093) could be the whole difference. One binary per source cannot tell a
difference of the source from a difference of the placement. E104 builds both sources in several placements.

## Design

- Sources: `old`, the current `main`; `new`, the same with `../100-cheaper-unpacking/raw/e100.patch`.
- Five layouts per source, 10 binaries. Layout 1 is the plain build. In layouts 2 to 5, every translation unit of the extension starts with an unused block of
  padding in a code section of its own, `16 * ((37 * i + 23 * k) % 61 + 1)` bytes for layout `i` and translation unit `k` (`raw/build.sh`). The padding of a
  layout is the same for both sources. It moves the functions of the extension against each other and moves all code that is linked behind them; the code that is
  linked before the extension lies at the same place in every binary, old and new. The block is never executed.
- Check before the timing: the addresses of the hot functions differ between the layouts, and the instructions of a function that the patch does not change are the
  same.
- Measurement: the ten join shapes, each in a process of its own, 5 timed executions, with 1 and with 16 threads, 4 rounds. One round runs all 10 binaries of one
  thread count; the order rotates and turns around between the rounds. The build lock is held for one round, then released for 5 seconds.
- Per shape and source: per binary the median over the rounds of the round medians, then the median of the 5 layouts. The smallest and largest layout are reported.
- TPC-H is not repeated: E100 measured 0.9998 (1 thread) and 0.9989 (16 threads). The runs of E100 are not pooled into this measurement.

## Rules (fixed before the first timing)

- (a) `dense_orders_three_columns`: the median over the layouts is at least 5 % faster with 1 thread and with 16 threads, and `new` is faster than `old` in each of the
  five layouts, with both thread counts.
- (b) Every other shape: the median over the layouts is at most 1.5 % slower with 1 thread and at most 3 % slower with 16 threads.
- (c) The peak memory, the comparisons and the sanitizers of E100 count if the source is the one of `e100.patch`; the daily gate and the comparisons with DuckDB run
  again on the final merged source.
- No repeat if a rule fails; then the idea is closed.

## What each outcome means

| Outcome | Meaning | Action |
|---|---|---|
| (a) and (b) hold | The gain does not depend on the placement, and the loss that E100 saw on `sparse_text` is not a property of the source. | Apply the patch. |
| (b) fails on `sparse_text`, `new` slower in all or most layouts | The loss belongs to the source, not to one placement: the patch changes code that the shape does run (for example the inlining in `physical_unchained_join.cpp`), or moves it in a way that all layouts share. | Close the idea. |
| (b) fails on another shape | As above for that shape. With 20 combinations of shape and thread count, a false failure by noise is possible; the rule still decides. | Close the idea. |
| (a) fails | The gain of E100 depended on the placement or on the run. | Close the idea. |

The design cannot show effects of placements that none of the five layouts has, and the code linked before the extension never moves.

## Check of the layouts, before the timing

`raw/verify.txt`, `raw/build.log`, `raw/padding.txt`. The addresses of `PhysicalUnchainedJoin::ExecuteInternal`, `Sink` and `read_packed_values` differ between the five
layouts of each source; between layout 1 and each other layout 12,676 functions move, 11,957 of them without `dse` in their name (DuckDB code linked behind the
extension). The instructions of each checked function, without the addresses in them, are the same in the five layouts of a source; those of `LengthFun`, which the
patch does not change, are the same in all 10 binaries.

## Results

Median over the five layouts in ms, the change, the number of layouts in which `new` was faster, and the range of the change over the layouts
(`raw/evaluation.txt`, `raw/results/`).

| Shape | 1 thread: old / new | change | faster | per layout | 16 threads: old / new | change | faster | per layout |
|---|---|---|---|---|---|---|---|---|
| `sparse_one_column` | 512.0 / 510.5 | -0.29 % | 2/5 | -0.3 to +0.0 | 88.5 / 88.5 | +0.00 % | 2/5 | -1.1 to +1.7 |
| `sparse_one_null` | 520.5 / 520.5 | +0.00 % | 1/5 | -0.3 to +0.2 | 91.5 / 91.5 | +0.00 % | 1/5 | -1.1 to +1.1 |
| `sparse_three_columns` | 1082.5 / 1082.5 | +0.00 % | 3/5 | -0.1 to +0.3 | 147.0 / 147.0 | +0.00 % | 2/5 | -1.4 to +1.7 |
| `sparse_text` | 978.5 / 976.5 | -0.20 % | 4/5 | -0.7 to +0.3 | 157.0 / 157.5 | +0.32 % | 1/5 | -0.3 to +0.6 |
| `sparse_ten_percent_match` | 650.5 / 650.0 | -0.08 % | 2/5 | -0.4 to +0.1 | 99.5 / 99.5 | +0.00 % | 1/5 | -1.0 to +1.5 |
| `sparse_duplicates` | 417.0 / 415.0 | -0.48 % | 5/5 | -0.5 to -0.1 | 69.5 / 69.5 | +0.00 % | 1/5 | -1.4 to +0.7 |
| `dense_duplicates` | 303.0 / 300.5 | -0.83 % | 4/5 | -1.6 to +0.0 | 45.0 / 44.0 | -2.22 % | 5/5 | -5.4 to -1.1 |
| `dense_skewed` | 260.0 / 259.0 | -0.38 % | 3/5 | -1.7 to +0.4 | 41.5 / 41.5 | +0.00 % | 3/5 | -2.4 to +2.5 |
| `dense_three_columns` | 1237.0 / 1236.0 | -0.08 % | 2/5 | -0.8 to +0.4 | 124.5 / 124.5 | +0.00 % | 2/5 | -1.2 to +0.8 |
| `dense_orders_three_columns` | 549.0 / 453.0 | -17.49 % | 5/5 | -17.9 to -17.2 | 67.5 / 60.5 | -10.37 % | 5/5 | -11.1 to -7.5 |

- (a) holds: `dense_orders_three_columns` -17.5 % with 1 thread and -10.4 % with 16, faster in each of the five layouts.
- (b) holds: no other shape is slower with 1 thread; with 16 threads at most `sparse_text` +0.32 %.
- (c): the source that was built is `e100.patch` on `main`, whose sources in `src/` and `duckdb_extension/` are those of E100's baseline, so E100's peak memory and
  sanitizer results count. The daily gate and the comparisons with DuckDB ran again on the merged source (below).

## Why this is a fair new test of a change that E100 rejected

E100's rule was fixed and E100 failed it, so its verdict stays. It compared one binary per source, so it could not tell the effect of the source from the effect of
where the code lies, and the shape over the limit does not run the changed code. E104 asked a different question, with its rules and the meaning of every outcome
fixed before the first timing, including the outcome that would have confirmed E100, a tighter limit for the other shapes (1.5 % instead of 2 % with 1 thread), no
pooling with E100's runs and no repeat. Over five placements `sparse_text` is -0.20 % with 1 thread (-0.7 to +0.3 %): the +2.02 % of E100 was not a property of
the source.

## Micro benchmarks

`bench/micro/extension_bench.cpp` used the removed functions of `PackedColumn`. The cases `pack_values` and `unpack_values` keep their names and input and now call
what the extension runs. `unpack_values` also loses the test for NULL of every word, which the extension now runs only for a column that holds NULL: its change in
CodSpeed is not a pure speedup of the same work.

A short local run on the build machine, items per second, `main` before and this change (`raw/micro.txt`): `pack_values` 408 and 383 M/s to 619 and 549 M/s (in L2 and
beyond), `unpack_values` 887 and 884 M/s to 5.50 and 4.70 G/s. The suite was configured with the copied Google Benchmark sources of the build machine.

## Checks of the merged source

- Comparisons with DuckDB (`duckdb_extension/test/compare_joins.sh`, the release binary of layout 1, whose sources in `src/` and `duckdb_extension/` are the merged
  ones): 368 ok, 0 failures.
- Daily gate (`check-includes`, `format-check`, debug build, tests): 156 of 156 tests passed. `lint`: clean.
- `tests/packed_values_test.cpp` differs from `e100.patch`: `lint` reported the complexity of one test function and two conversions from `signed char`, so the
  checks of the decoded values moved into a helper. No source that the extension or the benchmarks use differs from the patch.
