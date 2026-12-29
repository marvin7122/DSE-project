# E115: the join type as a compile-time value in the match loops of the probe

**Verdict: rejected by rule 3.** After the 32 rounds that the rule asks for, `tpch4` and `tpch6` with 16 threads are 3.4 % and 3.6 % slower than the
control (limit 3 %). Rules 1, 2 and 4 hold: `sparse_duplicates` with 1 thread is 9.1 % faster. The rules and expectations below were committed before the
first time measurement. The source commit (`f6dace4`) is not to be merged.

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

## Gates

`raw/gate.sh`, `raw/results-gate/`, `raw/gate.log`. Form 3 is the committed source (`f6dace4`).

**Generated code** (`loops.txt`). In `packed6` the match loops are inlined into `probe_chunk` or `ExecuteInternal` (and into the dense table's
`for_each_match_batched`, which holds two comparisons with the value of `JoinType::SEMI`). In all three forms no symbol with a match loop compares with that
value: the test is gone. The comparisons that remain are in `ExecuteInternal`, outside the loops. In form 3 each of the three kinds of loop (dense table,
unchained table with every match, unchained table with the first match of each row) is one function `list_matches` per tuple size, with the table's loop and
the visitor inlined, so whether the caller is inlined no longer matters. In form 2 the compiler made the block probe (`visit_candidate_slots`) a function of
its own and `sparse_duplicates` executes 22 % more instructions.

**Instructions, cycles and screen**, 1 thread, against `packed6` (instructions and cycles of the whole process, one execution; time from 3 rounds):

| `sparse_duplicates` | instructions | cycles | time |
|---|---|---|---|
| control | 1.000 | 0.997 | 1.000 |
| form 1, no attribute | 0.993 | 0.914 | 0.927 |
| form 2, `noinline` | 1.217 | 1.129 | 1.138 |
| form 3, `noinline`, `flatten` | 0.991 | 0.910 | **0.906** |

Dense duplicate shapes with form 3: instructions 0.973, cycles 0.94 to 0.96, time 0.98 to 0.99. The other shapes: instructions within 0.3 % of `packed6` in
every form. Form 3 is chosen by the rule above (nowhere slower than the fastest form), and the screen passes (9 % against the required 2 %).

**Results.** Form 3 passes all 370 comparisons of `compare_joins.sh`. The first version of the new case `semi_no_free_key` did not reach the loop for semi
joins: a mutant that lists every match there passed all comparisons, because DuckDB filtered the ends of the key range off the build side. With the ends on
both sides the mutant returns 361,069 rows instead of 192,287, and the committed case holds that query.

## Results

`raw/full.sh`, `raw/extra_rounds.sh`, `raw/evaluate.py`, `raw/results/`, `raw/result.txt` (all rounds), `raw/result-16rounds.txt` (before the further
rounds). The plain build of the committed source is byte-identical to form 3 of the gate (`raw/full.log`).

| shape, change of the median of the layouts | 1 thread | per layout | control | 16 threads | control |
|---|---|---|---|---|---|
| `sparse_duplicates` | **-9.1 %** | -8.9 -9.1 -9.1 | -0.2 | -3.6 % | -1.4 |
| `sparse_one_column` | +0.1 % | +0.1 -0.1 +0.1 | 0.0 | -0.6 % | -1.1 |
| `sparse_one_null` | +0.3 % | +0.3 -0.3 +0.3 | +0.2 | +1.1 % | -0.5 |
| `sparse_three_columns` | -0.1 % | -0.1 +0.1 +0.4 | -0.1 | -0.3 % | -0.7 |
| `sparse_text` | -0.7 % | -0.6 -1.8 -0.4 | 0.0 | -0.3 % | -0.6 |
| `sparse_ten_percent_match` | +0.2 % | +0.2 -0.2 +0.2 | +0.2 | 0.0 % | -1.0 |
| `dense_duplicates` | -0.9 % | -0.2 -1.6 -1.6 | 0.0 | -1.1 % | -3.4 |
| `dense_skewed` | 0.0 % | -0.6 0.0 0.0 | -0.4 | +1.2 % | +1.2 |
| `dense_three_columns` | +0.2 % | +0.4 0.0 0.0 | +0.5 | -0.4 % | -0.8 |
| `dense_orders_three_columns` | -0.4 % | -0.4 -0.1 -0.4 | -0.3 | +0.8 % | +0.8 |

| rule | limit | measured | holds |
|---|---|---|---|
| 1, `sparse_duplicates` 1 thread | at most -4 %, each layout below the control | -9.1 %; -8.9, -9.1, -9.3 against `packed6`, control -0.2 | yes |
| 1, 16 threads | not above the control | -3.6 %, control -1.4 % | yes |
| 2, other shapes | +1.5 % / +3 % | at most +0.3 % / +1.2 % | yes |
| 3, TPC-H total, 1 / 16 threads | 1.005 | 1.002 (8 rounds) / 0.998 (16 rounds), 0.987 (32 rounds) | yes |
| 3, per query, 1 thread | 2 % above the control | at most +1.99 % (`tpch7`) | yes |
| 3, per query, 16 threads | 3 % above the control | `tpch4` +3.4 %, `tpch6` +3.6 % (32 rounds) | **no** |
| 4, results | - | 370 comparisons under ASan and UBSan, 0 failures; TSan 370 ok, 0 reports, control 50 reports; daily gate (156 tests), lint and the extension's lint in the commit hook clean | yes |

**What the two queries show.** Both have a median ratio to `packed6` of 1.0000; they are over the limit because the control's is 0.966 and 0.964. `tpch6`
has no join, so it does not run the changed code. The times come in steps of 1 ms on queries of about 28 and 13 ms, and the control's ratios have an
interquartile range of 13 and 21 %. Rule 3 asks more of these queries than the measurement can resolve. That is a fault of the rule, found after the
measurement, and the verdict stays.

**Against the expectations.** `sparse_duplicates` -9.1 % with 1 thread (expected 6 to 9 %) and -3.6 % with 16 (expected unchanged); the other shapes within
1 % with 1 thread as expected; TPC-H 1.002 with 1 thread (expected 0.99 to 1.00). The case expected to fail did: a single query of a few milliseconds with 16
threads.
