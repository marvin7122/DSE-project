# E117: a per-query rule for TPC-H that the measurement can resolve, and E115's source judged by it

## Question

E115 was rejected because `tpch4` and `tpch6` with 16 threads were more than 3 % slower than the control, although the
timer resolved only 1 ms on queries of 13 to 28 ms and `new against control` added the control's noise to the
candidate. Part A: how is a query judged so that the limit can be resolved? Part B: does the source of E115
(`f6dace4`, unchanged) pass?

## Part A: the method

The method is in `research/PROTOCOL.md`, "Per-query gate". It was built and calibrated with `packed6` against copies of
it (the same bytes), before any candidate was measured with it:

1. Pilot: all 22 TPC-H queries (SF10), 24 rounds with 1 thread and 60 with 16, `packed6` against three copies of it.
2. Plan: per query the rounds that bring the interval's half width to half the limit, 1.5 times as many as the pilot's
   half width asks for, at least 12 and at most 100 (1 thread) or 300 (16 threads); 2 counted executions per start with
   1 thread, 10 with 16. A query whose time needs more than the cap and whose cycles need fewer is judged by cycles.
3. Proof of the false alarm rate: a fresh A/A evaluation with that plan, and 1000 evaluations drawn from its rounds.
4. Proof of detection: a binary whose probe spins for a fixed number of cycles per probe row (`main`, not committed),
   judged by the same plan; its true slowdown per query is that of all rounds.

## Part B: E115's source, rules fixed before timing

The source is `f6dace4` unchanged. All data is measured afresh with the gate of part A; nothing measured in E115 enters
the verdict. Binaries: the three code layouts of the source that E115 built (`e115-final`, `e115-new2`, `e115-new3`)
against `packed6`, and for the shapes also the three layouts of `main` (`packed6`, `e115-old2`, `e115-old3`).
The ten shapes of `run_shapes.sh` are measured in rounds that start `packed6` and the other five binaries next to each
other: 12 rounds with 1 thread (2 counted executions per start) and 30 with 16 (10). TPC-H runs with the plan of part A.

1. Shape `sparse_duplicates`, 1 thread: at least 4 % faster than `packed6` in the median of the three layouts; with
   16 threads not slower than the median of the layouts of `main`.
2. No other shape more than 1.5 % (1 thread) or 3 % (16 threads) slower than `packed6` in the median of the layouts.
   A shape's change is the 20 % trimmed mean of the paired ratios, per layout.
3. TPC-H total at most 1.005 of `packed6` with both thread counts: per layout the median over the complete rounds of
   the ratio of the summed query times, then the median of the layouts.
4. Every TPC-H query passes the gate of part A at both thread counts.
5. Correctness: the checks of E115 count if the source is byte-identical to `f6dace4`.

All hold: the change is kept. Otherwise it is rejected. No rule, plan or verdict changes after the timing.
