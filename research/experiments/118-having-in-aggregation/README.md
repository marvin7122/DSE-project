# E118: the dense aggregation returns only the groups that pass the `HAVING`

**Rejected on 2026-12-30: the change does nothing for query 18, so rule 1 cannot hold.** See "Result". The sections
before it are as written before the measurement.

Idea 69 of E112. Question, change, expectations and rules, committed before the first timing.

## Question

TPC-H query 18 groups `lineitem` into 1.5 million groups per scale factor and keeps the few with
`sum(l_quantity) > 300`. The dense aggregation returns every group, and a filter above it drops almost all. Does it pay
to test the condition inside the aggregation, so that the other groups never leave it?

## Change

After DuckDB's optimizer, the extension moves conditions of a filter above a dense aggregation into the aggregation
(`group_conditions.cpp`). A condition moves only if the result is exactly the same:

| Case | What happens |
|---|---|
| `aggregate <op> constant` with `=`, `<>`, `<`, `<=`, `>`, `>=`, both of the type of the result | moves |
| several such conditions joined by `AND` | all move |
| NULL result (`sum` of no value) | the group does not pass, as a comparison with NULL is not true |
| sums beyond 64 bits | compared as the 128 bits that would have been returned |
| another scale or type, so that DuckDB casts the result (`sum(l_quantity) > 200.555`, `count(*) > 2.5`) | stays |
| `OR`, `BETWEEN`, `IS [NOT] DISTINCT FROM`, `IS NULL`, an expression of results, a comparison with a key | stays |
| other conditions beside movable ones | stay in the filter |
| projections between filter and aggregation | the result must pass through each as a plain column |
| nothing left in the filter | the filter is removed |
| nothing left, but the filter drops columns (`projection_map`) | the filter stays with `TRUE`, so that the positions of the columns above do not change |

The last case was taken to be the one of query 18. That is wrong, see "Result". A constant on the left side needs no code: DuckDB's optimizer swaps the sides.

## Tests

`duckdb_extension/test/having.txt`: 31 queries, each compared with and without the dense aggregation with 1 and 8
threads, with the expected number of moved conditions and of filters in the plan. A build with a fault that an
environment variable selects (not committed) shows that the tests notice each of these faults: NULL sums pass,
`>` taken as `>=`, sums cut to 64 bits, the wrong function tested, a cast ignored, `OR` taken as `AND`, the remaining
conditions dropped, `IS DISTINCT FROM` taken as `<>`, the filter removed although it drops columns. The last fault
changes only the plan: no query was found whose result it changes.

## Expectations

The throwaway of E112 (the test inside `collect_groups`): query 18 11.6 % faster with 1 thread, 1.6 % with 16, within
the noise. Other queries do not change: without a condition, the aggregation does one test of an empty list per group.

## Rules, fixed before timing

All data is measured afresh. Queries are judged with the per-query gate of E117 (`research/PROTOCOL.md`, "Per-query
gate"), with its plan `plan-gate.csv`: at least 20 rounds, and a query without a verdict gets more rounds until its
interval is narrow enough, at most 100 (1 thread) or 400 (16 threads).

**Baseline and source (amendment before the first timing; no limit changes).** E119 is rejected, so the baseline is
main at e5361d1, which contains E115 and E116. The source under test is e5361d1 with aaba768 and 60a216e on top. The
baseline's three layouts are the binaries built for E116 from a source copy whose extension sources are identical to
those of e5361d1: `packed8` (a copy of `e116-f1`, layout 1), `e116-f2` (layout 2) and `e116-f3` (layout 3);
`packed8-control` is a second copy of the first. The new source is built as `e118-new1`, `e118-new2` and `e118-new3`
(layouts 1 to 3). The new layouts take turns against `packed8`. Besides query 18, the peak memory of every other query
whose plan changes is measured in the same way and reported; rule 5 applies to query 18 only.

1. Query 18: at least 8 % faster than the baseline with 1 thread, and not slower with 16, by the gate's estimate (the
   20 % trimmed mean of the paired ratios per layout, averaged over the layouts).
2. Every TPC-H query passes the gate at both thread counts: at most 2 % (1 thread) or 3 % (16 threads) slower than the
   baseline, and a verdict. No exception for any query.
3. TPC-H total at most 1.005 of the baseline with both thread counts: per layout the median over the complete rounds of
   the ratio of the summed query times, then the median of the layouts.
4. No shape more than 1.5 % (1 thread) or 3 % (16 threads) slower: median of the three new layouts against the median of
   the three old ones. A layout's change is the 20 % trimmed mean of the paired ratios to the baseline. The ten shapes of
   `run_shapes.sh`, in rounds that start all six binaries next to each other: 12 rounds with 1 thread (2 counted
   executions per start), 30 with 16 (10), disturbed starts repeated as in the gate.
5. Peak memory of query 18 at most 4 % higher than the baseline's: median of three runs per layout and thread count,
   each new layout against the old one with the same padding.
6. Results equal, on the source as measured: all comparisons of the extension under ASan and UBSan with 0 failures,
   ThreadSanitizer 0 reports with a control that does report, the daily gate and the linter clean, and clang-tidy on the
   extension files that E118 changes without a new finding. These may run after the timing, before the verdict.

All hold: kept. Otherwise rejected. No rule, plan or verdict changes after the timing.

## Result

Query 18 never took the new path. In its plan on SF10 the filter above the dense aggregation is
`finalize(sum(l_quantity)) > 300.00`: DuckDB aggregates `lineitem` once and passes the sum on as an aggregate state,
which the filter and the operators above finalize. `find_condition` accepts only a plain column, so nothing moves, and
all 15'000'000 groups still reach the filter (`raw/q18-plan.txt`).

The claim above that the kept filter with `TRUE` is query 18's case was wrong: it was never checked in the plan of query
18. No query of `having.txt` has this shape, and the comparisons of the TPC-H queries check only the results. The
throwaway of E112 put the test directly into `collect_groups`, so it did not depend on the plan and did not show this.

Measured before the gate, on the merged source (e5361d1 with aaba768 and 60a216e):

- All comparisons with DuckDB: 472 ok, 0 failures (`raw/comparisons.txt`).
- Deliberate faults: without a fault 62 ok, and each of the nine faults is noticed (`raw/faults.txt`,
  `raw/fault_switches.py`).
- Query 18, `packed8` against `e118-new1` alternating, 5 starts each of 3 warm executions (`raw/q18-throwaway.csv`):
  about 0.488 s against 0.500 s with 1 thread, no difference with 16. The plans are the same, so the 2 % are no effect
  of the change. The load average was still 6 at the start, from the runs just before.

Not done: layouts 2 and 3, the gate, the shapes, memory, sanitizers, daily gate, linter, clang-tidy.

The source is not published. Conditions on a finalized state are a new experiment, E121.

Lesson, now in `research/PROTOCOL.md`: before the rules are committed, show in the plan of the target query that the
change takes effect there.
