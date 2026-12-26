# E092: hot loops that do not depend on unrelated code

Status: rejected (2026-12-26). The hypothesis and the rule were written before the measurement.

## Question

The change of E091 moved shapes without any text by +15 % and -13 %, because GCC inlined and placed the hot loops of `physical_unchained_join.cpp` differently.
Can the hot loops be made independent of unrelated code in the same file? Users then get the fast version reliably, and later experiments measure their change
and not a decision of the compiler.

Before the change, the calls in the machine code (`raw/calls.sh`) show the following. In `sink` and in `sink` with the patch of E091 (`text`), no lambda or
function that runs once per key or per match is called: all of them are inlined already. The difference is one level higher. In `sink`, the loop of the probe
over the unchained table (`visit_candidate_slots`, once per chunk) is inlined into `ExecuteInternal`; in `text`, `ExecuteInternal` calls it.

## Change

1. `[[gnu::always_inline]]` on the functions and lambdas that run once per key or per match, and on the loops over one chunk that call them
   (`visit_candidate_slots`, `for_each_tuple_match_batched`, `for_each_match_batched`, `find_present_keys`, the two `find_unique_matches`). A lambda takes the
   attribute before its parameter list: GCC 14 and clang ignore it behind the list, with a warning.
2. For the extension only: `-falign-functions=64 -falign-loops=32`.

Binaries: `sink` (commit 1b22672 has the same source), `stable` (step 1), `aligned` (steps 1 and 2), and each of them with the patch of E091 as the unrelated
change: `text`, `stable-text`, `aligned-text`.

## Hypothesis (scale factor 10 data)

- The largest difference between a binary X and X with the patch, over the eight shapes other than `sparse_text` and `dense_three_columns` (which have a text
  column), falls from 15 % to at most 5 %.
- `sparse_duplicates` does not get slower than with `sink`.

## Rule

Kept is `aligned` or `stable` (the simpler one if both qualify) for which

- (a) this largest difference is at most 5 % with 1 thread,
- (b) no shape is more than 3 % slower than with `sink`, with 1 or 16 threads, and
- (c) the TPC-H ratio to `sink` is at most 1.01 (16 threads, 16 rounds, `REPETITIONS=3`, order rotated), with a copy of `sink` (`control`) from 0.99 to 1.01.

Otherwise the change is rejected. A value is the median over 4 rounds of the per-round medians. The order of the binaries is rotated in every round; 16 threads
are measured for `sink`, `stable` and `aligned`.

A separate check of E089, without a rule: its gain of 14 % on `sparse_duplicates` was measured between the binaries `cores` (commit a8a4cde) and `lists`.
`cores-aligned` is a8a4cde with the same kind of change as the better variant, measured against that variant with 1 thread and 4 rounds.

## Result

The change is rejected by part (a) of the rule. The source is as before, and both steps are in `change.patch` (the CMake hunk is step 2).

The mark does what it was meant to do for the probe of the unchained table, but one shape, `dense_orders_three_columns`, still moves by 14 % with the unrelated
change. In the calls of the new binaries, `visit_candidate_slots` no longer exists as a symbol of the join, and no function is called once per key or per match.
The copies of `find_places` that remain come from the explicit instantiation of the table and are not called by the probe.

Change of the time of X with the patch against X in %, 1 thread, medians over 4 rounds:

| Shape | `sink` | `stable` | `aligned` |
|---|---|---|---|
| `sparse_one_column` | -4.5 | -0.4 | +0.0 |
| `sparse_one_null` | -0.4 | -0.4 | -0.8 |
| `sparse_three_columns` | +2.0 | +0.3 | -0.5 |
| `sparse_text` (has a text) | +26.7 | +27.5 | +29.8 |
| `sparse_ten_percent_match` | +0.1 | +0.1 | -0.1 |
| `sparse_duplicates` | +14.4 | +0.4 | +0.1 |
| `dense_duplicates` | +0.5 | -0.2 | -0.6 |
| `dense_skewed` | -0.4 | -0.2 | +0.0 |
| `dense_three_columns` (has a text) | +0.3 | +0.0 | +0.2 |
| `dense_orders_three_columns` | -13.4 | -14.3 | -14.7 |

Against `sink`, medians in ms and change in %:

| Shape | 1 thread: sink | stable | aligned | 16 threads: sink | stable | aligned |
|---|---|---|---|---|---|---|
| `sparse_one_column` | 560 | -0.6 | -0.6 | 88 | +0.0 | +1.1 |
| `sparse_one_null` | 530 | -1.2 | -0.2 | 90 | -0.6 | +1.1 |
| `sparse_three_columns` | 1095 | -2.1 | +0.0 | 152 | -1.3 | +0.7 |
| `sparse_text` | 1004 | -2.5 | -2.8 | 156 | -0.3 | +0.3 |
| `sparse_ten_percent_match` | 650 | +0.0 | +0.3 | 99 | +0.5 | +0.5 |
| `sparse_duplicates` | 420 | -7.2 | -7.0 | 69 | -2.2 | -5.1 |
| `dense_duplicates` | 312 | -1.0 | -1.1 | 45 | +0.0 | -1.1 |
| `dense_skewed` | 272 | -0.7 | -1.1 | 40 | -3.7 | +2.5 |
| `dense_three_columns` | 1255 | +0.1 | +0.2 | 124 | +0.4 | +0.4 |
| `dense_orders_three_columns` | 684 | +0.8 | +1.2 | 98 | +0.5 | +0.0 |

TPC-H, 16 threads, 16 rounds, ratios to `sink` of the sums paired by round. In the first run the copy of `sink` was outside of 0.99 to 1.01, so it was run once
more.

| Run | Binary | median | min | max |
|---|---|---|---|---|
| first (not valid) | control | 0.9842 | 0.936 | 1.048 |
| | stable | 1.0143 | 0.922 | 1.084 |
| | aligned | 0.9908 | 0.930 | 1.049 |
| second | control | 0.9962 | 0.902 | 1.110 |
| | stable | 0.9995 | 0.919 | 1.044 |
| | aligned | 0.9896 | 0.903 | 1.103 |

The rule: (a) is not met (largest difference 14.3 % for `stable`, 14.7 % for `aligned`); (b) is met by both; (c) is met by both in the valid run. Without
`dense_orders_three_columns`, the largest difference would be 0.4 % for `stable` and 0.8 % for `aligned`, but the rule names all eight shapes.

Compared with the hypothesis:

- The difference was expected to fall to at most 5 %. It did for seven shapes, but not for `dense_orders_three_columns`.
- `sparse_duplicates` is not slower than with `sink` but 7 % faster with one thread.
- The second step (alignment of functions and loops) shows no effect of its own.
- `dense_orders_three_columns` is probably not a matter of the compiled loops. Alone in a process of its own, eight times in a row, `stable` and `stable-text`
  take 6.52 and 6.42 s and nearly the same instructions and cycles (`raw/profile/`), where the shapes run shows 14 %. The likely cause is the state that the
  earlier shapes leave in the process, such as where the allocator places memory; the patch changes what the build allocates. This is not proven. Single rounds
  also jump between the two levels with the same binary (`text`: 582, 579, 684, 604 ms).

## Check of E089

`cores-stable` is commit a8a4cde with the mark of step 1, measured against `stable` with one thread, 4 rounds.

| Shape | cores-stable | stable | change |
|---|---|---|---|
| `sparse_duplicates` | 483 | 390 | -19 % |
| `dense_duplicates` | 332 | 310 | -7 % |
| `dense_skewed` | 286 | 270 | -6 % |
| `sparse_one_null` | 552 | 540 | -2 % |
| `dense_orders_three_columns` | 701 | 688 | -2 % |

All other shapes change by less than 1 %. The gain of E089 on `sparse_duplicates` does not disappear when the loops are forced into their callers, so E089 needs
no correction. (`stable` also contains E090, which changes the build.)

## Tests

All six binaries ran 316 comparisons with DuckDB without a difference. `make daily` passed 145 of 145 for `stable`, `stable-text`, `aligned` and `aligned-text`
(`raw/build-*.log`). `cores-stable` ran 286 comparisons without a difference (the older test file) and passed `make daily` after its files were formatted; the first
try stopped at the format check (`raw/build-cores-stable-unformatted.log`), before any measurement. The sanitizers did not run, because the change was rejected.

Raw data: `raw/` (shapes, TPC-H, `evaluation.txt`, `evaluation-second.txt`, lists of calls, scripts, profile). The profile was taken after the decision.
