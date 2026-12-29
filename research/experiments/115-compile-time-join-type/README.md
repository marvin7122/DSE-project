# E115: the join type as a compile-time value in the match loops of the probe

Status: question, rules and expectations, committed before the first time measurement.

## Question

The probe of the join operator appends every match of a chunk to its lists. For each match it tests whether the join is a semi join, which returns a row once.
The compiler usually moves this test out of the loop, but not always: in the diagnosis of E113 a build that kept the test inside the match loop took 4.4 % more
time on `sparse_duplicates` with 1 thread, and a throwaway that made the test a compile-time property made `main` itself 8 % faster there
(`x0`, `bound.sh` of E113). Does the change hold as a measured step on `main`, over code layouts, all shapes and TPC-H?

## Change

One dispatch per chunk chooses a type that names the kind of match list (every match, or the first match of each row). The function with the loops takes it
as a template parameter, so the loop of an inner join holds no test. Base: `main` at `3a0c2a6`. Baseline `packed6` (built from `d70d2b8`, whose `src/` and
`duckdb_extension/` equal those of `3a0c2a6`), control `packed6-control`. Source: the diagnosis of E113 (`experiments/113-filter-repaired/`).

How the compiler places the function with the loops is part of the change. Three forms are built: (1) no attribute, (2) `[[gnu::noinline]]`, so that the
loops are compiled the same whatever their caller holds, (3) `[[gnu::noinline, gnu::flatten]]`, which also inlines every call inside it, so that no inlining
decision of the compiler is left. **Chosen:** form 3, unless the screen (3 rounds, 1 thread) finds it more than 1 % slower than the fastest form on
`sparse_duplicates`, `dense_duplicates` or `dense_skewed`; then the fastest form, stated with its measurement.

## Gates before the full measurement

- All ten shapes, one execution each, 1 thread: user-space instructions and cycles of every form against `packed6`. Recorded, because E113's loss was more
  cycles for the same instructions, which an instruction count alone does not show.
- Screen: 1 code layout, 3 rounds, 1 thread. `sparse_duplicates` must gain at least 2 %; otherwise stop.

## Rules

Measurement: the ten shapes, 3 code layouts of old and of new (E104), `packed6` and its copy, 4 rounds with 1 thread and 4 with 16, order rotating; per
binary and shape the median over the rounds; per source the median of its three layouts. All of TPC-H with the plain builds: 8 rounds with 1 thread, 16 with
16. One hold of the build lock per round.

1. `sparse_duplicates`, 1 thread: the median of the layouts at least 4 % faster than that of the old layouts, and each new layout's ratio to `packed6` below
   the control's. With 16 threads: the change of the median of the layouts not above the control's change.
2. No other shape more than 1.5 % (1 thread) or 3 % (16 threads) slower in the median of the layouts.
3. TPC-H: the sum of the per-query medians at most 1.005 of the baseline's (median over the rounds of the ratio paired by round) with both thread counts. No
   query more than 2 % (1 thread) or 3 % (16 threads) slower than the control: median ratio to the baseline minus median ratio of the control to the
   baseline. A query's control spread is the interquartile range of the control's ratios over the rounds. If a query is over its limit and its spread is
   above that limit too, as many rounds again are measured (all queries) and it is judged on all rounds.
4. Results equal: tests, the daily gate and lint clean, 368 comparisons with DuckDB under ASan and UBSan with 0 failures, TSan with 0 reports and a control
   that does report.

All hold: the change is kept. Otherwise it is rejected. No rule or verdict changes after the measurement.

## Expected

- `sparse_duplicates`, 1 thread: 6 to 9 % faster (the throwaway: 8 %). 16 threads: unchanged within 2 %.
- `dense_duplicates`, `dense_skewed`, which use the changed loop with the dense table: within 1 %. The other seven shapes do not run the loop and stay
  within 1 % of the old layouts.
- TPC-H: 0.99 to 1.00.
- **Most likely to fail:** rule 3 for a single query of a few milliseconds with 16 threads, from noise; among the shapes, a dense duplicate shape whose loop
  the compiler arranges differently.
