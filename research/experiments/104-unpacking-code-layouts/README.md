# E104: is the cheaper unpacking a gain once the placement of the code is averaged out?

Status: in progress. The design, the rules and the meaning of the outcomes were written before the first timing.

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
