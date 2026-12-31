# E125: integers stay in the tuple beside the stored row (idea 70)

**Verdict: kept.** All six rules below hold on the frozen source c93a36e. The rules were committed before the final
measurement (adfc270).

**Reach.** The path is taken by 1 of the 10 shapes (`dense_three_columns`) and by none of the TPC-H queries, so TPC-H
here only tests for harm.

## Question

E123 found that `dense_three_columns` takes 25 % less time if its two integer build columns stay in the tuple and only
the text comes from DuckDB's stored row. What is the smallest implementation that keeps this gain without a way that
ends a query or changes the plan while it runs?

## Design (written before the code)

- Inner joins of `physical_unchained_join` whose build columns include an integer that can be packed (E096) and a
  column that does not fit into a payload. Other joins stay as before.
- The payload holds the packed integers below the number of the row: a segment of up to 2048 rows that follow each
  other in memory, and the place in it. Every segment holds at least one row, so the numbers of a build side of at most
  `n` rows are below `n * 2048`, whatever the layout of DuckDB's blocks.
- `n` is a guaranteed bound that the planner derives: the `max_cardinality` of a table scan
  (`TableScanCardinality`: all rows of the table and the ones that the transaction added), through filters and
  projections, which add no row. Every other operator gives no bound, and so does a statement that changes a table. `NodeStatistics::max_cardinality` itself cannot be read at physical planning: DuckDB
  2.0.1 uses it while it propagates statistics and keeps only the estimate on the operators.
- The path is taken only if the bits of the integers and of the numbers for `n` rows fit into 64.
- It can only pay if the stored rows do not stay in the cache. A smallest estimated number of build rows is derived
  from a microbenchmark on shapes, not from TPC-H.
- There is no way out at `Finalize`: the columns are fixed by the planner.

## Is the bound still a bound when the plan runs?

- Prepared statements (SQL `PREPARE` and the C++ `Prepare`, which wraps the statement in one): DuckDB 2.0.1 sets
  `always_require_rebind` for a prepared plan that reads a table (`optimizer.cpp`, `ContainsDataSource`), so every
  execution plans again.
- Rows of the own transaction that are not committed: `TableScanCardinality` adds them (`local_storage.AddedRows`).
- Rows that another connection commits: a statement is planned and run in one transaction, which does not see rows
  that were committed after its snapshot. `GetTotalRows` may count them, which only makes the bound larger
  (`raw/snapshot.cpp.txt`).
- A statement that adds rows while it runs: no bound if any operator of the plan is an insert, update, delete or merge.
- Deleted rows: `GetTotalRows` still counts them, so they only make the bound larger.
- Segments: a segment is opened only to number a row, which gets its place 0, so every segment holds at least one
  row. A build side of `n` rows therefore opens at most `n` segments for any number of threads, also if every thread
  leaves its last segment unfinished or no two rows follow each other. The largest number is below `n * 2048`.
- If the bound were wrong, `Sink` throws `InvalidInputException` for the first number that does not fit, in release
  builds too. No statement is known that reaches it.

`test/changes.txt` has a prepared statement and uncommitted rows that need one more bit than the plan before them.

## Which joins take the path

With the final binary, of the ten shapes and the 22 TPC-H queries only `dense_three_columns` has a join on the new
path. Also without the smallest number of build rows, no TPC-H query has one. So it is not the criterion that excludes
the joins E123 counted there, but the rest of the rule, mostly the missing bound for a build side that is not a filtered
scan (not checked join by join).

## Smallest number of build rows (`raw/micro.sh`, `raw/micro/`)

Build tables of 1000 to 8 million rows with two `INTEGER` columns and a short text, 16 million probe rows with random
keys, a query that reads one or two of the integers, a binary without the criterion against `packed10`, 5 alternating
starts. Median of the ratios at 1 thread:

| Build rows | 1000 | 10,000 | 30,000 | 100,000 | 300,000 | 1,000,000 | 3,000,000 | 8,000,000 |
|---|---|---|---|---|---|---|---|---|
| two integers | 0.982 | 0.929 | 0.907 | 0.907 | 0.911 | 0.757 | 0.840 | 0.997 |
| one integer | 1.049 | 1.028 | 0.996 | 1.004 | 1.005 | 0.871 | 0.923 | 0.989 |

With 16 threads the small sizes are too noisy to say anything (single ratios from 0.66 to 1.28); from 1 million rows
the medians are between 0.83 and 0.99. One integer loses 3 to 5 % up to 10,000 rows and is neutral from 30,000 rows.
The join therefore takes the path from an estimate of 32,768 build rows, where rows of about 32 bytes no longer fit into
the second-level cache of 1 MiB. At 8 million build rows the gain is absent (0.997 with two integers and 1 thread).
This is unexplained: neither counters nor a profile were taken at that size. The threshold is not tuned any further.

## Checks

- Daily gate on the build server: includes, format, debug build with sanitizers, 181 of 181 tests.
- `compare_joins.sh`: 534 ok, 0 failed, with the cases of `beside_rows.txt` and the three new ones of `changes.txt`.
- Deliberate faults, each caught (`raw/mutate.py`, `raw/faults.sh`):

| Fault | Caught by |
|---|---|
| wrong mask for the place in a segment | two unit tests; 40 failed comparisons |
| a segment is kept although the next row does not follow in memory | two unit tests |
| the width condition allows one bit too many | one unit test |
| the row number overlaps the packed values by one bit | three unit tests |
| a statement that writes gets a row bound | `change-own_insert_row_number` (1,1 joins instead of 0,0) |

The first two versions of that last case did not catch the fault: their plans never had the new path.

Not run: ASan+UBSan and TSan of the extension, the per-query gate, peak memory, layouts.

## Bound (`raw/bound.sh`, `raw/bound/`)

Final binary against `packed10`, 7 alternating starts of one cold and 3 warm executions; median ratio of the paired
starts (smallest, largest):

| Query | 1 thread | 16 threads |
|---|---|---|
| `dense_three_columns` | 0.760 (0.753, 0.766) | 0.751 (0.736, 0.774) |
| `sparse_three_columns` | 1.000 (0.997, 1.012) | 0.998 (0.938, 1.060) |
| Q2, Q5, Q7, Q9, Q10, Q16, Q18, Q21 (same plans) | 0.987 to 1.012 | 0.992 to 1.041 |

`dense_three_columns` takes 22.5 % fewer cycles at 1 thread (23 % at 16) with 1.6 % (1.1 %) fewer instructions. The
largest median of an unchanged plan is Q5 with 16 threads, 1.041 (0.951, 1.123).

The source was then restructured for the lint (one optional `NumberedRows`, two helper functions). The binary of the
committed source repeated the comparisons (534 ok), the unit tests with their four faults, and the first two rows of the
bound (`raw/bound-final/`): `dense_three_columns` 0.760 (0.754, 0.765) at 1 thread and 0.752 (0.730, 0.764) at 16,
`sparse_three_columns` 1.001 (0.987, 1.002) and 1.018 (0.995, 1.045). The path counts, the microbenchmark and the other
queries of the bound are from the binaries before it, whose plans are the same.

## Rules, fixed before the final measurement

**Source.** c93a36e (`src/` and `duckdb_extension/src`); `origin/main` is still 1d8a52a, the base of the branch and the
source of the baseline `packed10`. Any later change of `src/` or `duckdb_extension/src` voids the timing.

**Binaries.** `e125-r1` to `r3`, three code layouts of the frozen source (the padding of E104 and E115; `r1` is the plain
build), against `packed10`; `packed10-control` is a byte-identical copy of the baseline that runs beside them and is only
reported.

**Order.** 1. `compare_joins.sh` with the Release build, with ASan and UBSan, and with TSan and its control; a failure or
a report about our code stops the experiment. 2. The timing. 3. Peak memory.

**Keep only if all of these hold.**

1. `dense_three_columns`: the upper end of the 95 % interval of the ratio to `packed10` is at most 0.85 in each of the
   three layouts, with 1 and with 16 threads (`query_gate judge`, one layout per call).
2. Each of the nine other shapes: the median of the three layouts' ratios to `packed10` is at most 1.015 with 1 thread
   and 1.03 with 16 (per layout the 20 % trimmed mean of the paired ratios, `query_gate summary`; `plan-shapes.csv`,
   every round starts all five binaries). E120 also subtracted the spread of padded baseline layouts; there are none
   here, so nothing is subtracted.
3. TPC-H: the per-query gate (`plan-gate.csv`, the three layouts taking turns against `packed10`, at most 2 % slower
   with 1 thread and 3 % with 16) raises no objection for any of the 22 queries at either thread count. No exception. A
   query without a verdict gets more rounds by the width of its interval only, up to 100 with 1 thread and 400 with 16.
4. TPC-H total: at most 1.005 with 1 and with 16 threads (per layout the median over the complete rounds of the ratio of
   the summed times, then the median of the layouts).
5. Peak memory: for `dense_three_columns` and every TPC-H query, with 1 and with 16 threads, each layout's median of 3
   runs is at most 1.04 of `packed10`'s.
6. All comparisons ok and no sanitizer report.

Otherwise the change is rejected. No rule, plan or verdict changes after the timing. A second TPC-H run of
`packed10-control` alone (20 rounds), after the judged runs, shows what the gate reports for an unchanged binary and
decides nothing.

## Results (2026-12-31, `raw/final/`): all six rules hold, kept

`raw/final/rules.py` evaluates rules 1 to 5 (`rules.txt`).

| Rule | Result | Limit |
|---|---|---|
| 1, `dense_three_columns`, 1 thread, layouts 1 to 3 | 0.763 / 0.771 / 0.760, upper ends 0.767 / 0.773 / 0.761 | 0.85 |
| 1, the same with 16 threads | 0.748 / 0.752 / 0.747, upper ends 0.750 / 0.754 / 0.748 | 0.85 |
| 2, largest ratio of another shape, 1 thread | 1.0086 (`sparse_text`) | 1.015 |
| 2, the same with 16 threads | 1.0096 (`dense_orders_three_columns`) | 1.03 |
| 3, TPC-H per-query gate | 0 objections in 44 verdicts; largest estimate +0.84 % (Q11, 16 threads, -0.42 to +2.06 %, 299 rounds) | none |
| 4, TPC-H total, 1 / 16 threads | 0.9991 / 0.9998 | 1.005 |
| 5, peak memory, largest of 138 ratios | 1.0075 (Q16); `dense_three_columns` 0.962 to 0.964 | 1.04 |
| 6, checks | 534 comparisons ok with each Release layout, under ASan with UBSan and under TSan; no report | ok |

TSan's control without the build side's lock reports 51 times. As TPC-H has no join on the new path, rules 3 and 4 only
show that nothing is harmed.

**What the reported judgements show.** Per layout, `query_gate judge` at 2 and 3 % leaves `sparse_text` (1 thread, two
layouts) and `dense_duplicates` (16 threads, two layouts) without a verdict; none of them is judged slower. Rule 2 uses
the median of the layouts, as fixed. The run of `packed10-control` alone, 20 rounds, leaves 17 of 44 TPC-H verdicts open
and estimates +8.9 % (+2.4 to +13.7 %) for Q11 with 16 threads for this byte-identical binary: that is what 20 rounds
resolve there, and why the judged run has up to 299.

**Run.**

- Stage 1 (`correct.sh`, `correct.log`, `checks/`): the script ended with `STOP: TSan failed or reported` although there
  was no report. It took TSan's report files as a sign of a report, but they hold only the summary of the matched
  suppression `race:NextRightSemiOrAntiJoin` of DuckDB's own list (`checks/tsan-suppression-summaries.txt`); none holds a
  warning. The timing script was changed to test for that instead.
- Shapes 13:00 to 14:17 server time.
- The TPC-H run stopped twice because `run_gate.sh` gives up after 20 disturbed starts in a row. The cause of
  the first abort (`tpch-aborted-by-foreign-build/`) is unknown. The folder name and a comment in `resume.sh` blame a
  build of another experiment that ran without the build lock; the log of that build (E124) shows that it held the lock
  and started 7 ms after the abort. The second (`tpch-aborted-2-unknown-process/`) was aborted beside an unknown process that kept one processor busy and was
  gone before it could be identified. The results of both were not read; only the discarded starts and the number of
  rounds were looked at.
- The third run, with the same binaries, plan and rules (`resume.sh`), ran from 14:36 to 17:51, then memory and the
  control to 19:17. Discarded and repeated starts: 11 in the shapes, 41 in TPC-H, 7 in the control.
- `origin/main` moved after the timing to e4e1817 (documents of E123 and E124 only, no source).
