# E122: why does the condition give 5 % where the throwaway of E112 gave 12 %?

## Question

E121 moves `HAVING sum(l_quantity) > 300` of TPC-H query 18 into the dense aggregation and gains 5.1 % with 1 thread.
The throwaway of E112, a test written into `collect_groups`, gave 11.6 %, against an older baseline (`packed6`). Is the
gap from the baseline or from the code, and if from the code, from what?

## Method of the diagnosis

Query 18 at SF10 with 1 thread, in one session, under the build lock, with the processors idle: `packed6` (E112's
baseline), `e112-having` (the binary E112 measured), `packed8` (today's baseline) and `e121-new1`.

1. Time: 7 rounds, each starting all four in rotating order, 1 cold and 3 counted warm executions per start.
2. Hardware counters: instructions and cycles of a whole start, 5 rounds.
3. A sampling profile: cycles per function of a start, and the instructions of the hot loop where the difference lies.

Candidates, none assumed: a generic evaluation per group instead of a loop for the type and comparison; the condition
runs after the group's values are written; a 128-bit comparison where 64 bits would do; DuckDB's filter operator stays
above.

Only what the numbers show is changed, as small as possible. Then the bound of E121 again: `packed8` against the new
build, 7 alternating starts of 3 warm executions, started near an idle load average. The rules are written after that
bound and before any layout is timed.

## Diagnosis

Query 18 at SF10, 1 thread, medians of 7 rounds; counters are the means of 5 starts of 4 executions (`raw/diagnosis-*`).

| Binary | Time | Cycles | Instructions |
|---|---|---|---|
| `packed6` (E112's baseline) | 0.489 s | 12.45e9 | 26.77e9 |
| `packed8` (today's baseline) | 0.490 s | 12.49e9 | 26.77e9 |
| `e112-having` | 0.433 s | 11.30e9 | 20.09e9 |
| `e121-new1` | 0.464 s | 11.96e9 | 21.96e9 |

- E112's gain holds against `packed8` (0.884): the gap is not from the baseline.
- `e121-new1` needs 1.87e9 instructions and 0.66e9 cycles more than `e112-having`, per group and execution about 31
  instructions and 11 cycles.
- The cycles are in the source operator: `GetDataInternal` takes about 2.60e9 cycles in `e121-new1` and 1.93e9 in
  `e112-having`. Sink and run finding differ by little.
- DuckDB's filter is no cause: `finalize` and its comparison take about 9 % of the cycles of `packed8` and are gone from
  the profiles of both other binaries.
- The condition does not run after the values are written: `collect_groups` tests it before.
- The 128-bit comparison is no cause: `e112-having` compares 128 bits as well, as a test of the high half and one
  comparison of the low one.
- Cause: the test per group is generic. For every group, `e121-new1` walks the list of conditions, looks up the
  function, asks whether it has a bitmap of values, tests its bit, loads both halves of the sum and jumps through a
  table on the comparison (`raw/diagnosis-hot-loops.txt`). `e112-having` loads the two halves and compares.

## Change after the diagnosis

The conditions are applied to the groups of one 64-bit word of the bitmap at a time (`select_groups`): the lookup of the
function and the NULL groups once per word, and a loop without a branch for each comparison (`select_matching`).
`collect_groups` then takes the remaining bits as before E118.

## Bound (2026-12-30): 14.4 % faster, on to the rules

One build (`e122-new1`) against `packed8`, query 18 at SF10 with 1 thread, 7 alternating starts of 3 warm executions,
started at a load average of 1.40 (`raw/bound-times.csv`): 0.487 s against 0.417 s, median of the paired ratios 0.856
(0.852 to 0.860). Counters of the same session (`raw/bound-counters.csv`): 11.01e9 cycles and 19.87e9 instructions,
below `e112-having` (11.19e9 and 20.08e9). The condition moved (`Group Conditions: 1`), the results of query 18 at SF10
are equal, and `having.txt` gives 68 ok, 0 failures.

## Rules, fixed before any layout is timed

**These rules were chosen after E121's 5.1 % was known**, and committed after the bound above. E118's minimum of 8 % on
query 18 falls away: `PROTOCOL.md` asks for no minimum gain since E025, so a small real gain counts. Fresh data decides;
neither E121's data nor the bounds count.

**Baseline and source.** The baseline is main's extension source (e5361d1; later merges changed documents only):
`packed8`, `e116-f2` and `e116-f3` (layouts 1 to 3). The source under test is 30fc991, built as `e122-v1`, `e122-v2`
and `e122-v3`.

**Amendment before any layout was timed: only this source reference changed** (before: 9f06483, `e122-new1` to 3). A
review of 9f06483 found that conditions moved past expressions that must see all groups: a volatile condition beside a
moved one was evaluated for fewer groups, and one that raises an error could raise none; with `filter_pushdown` disabled
the same held for a volatile column of a projection. 528e418 fixes this and formats the changed files; 30fc991 adds a
test. No rule and no limit changed. The deliberate faults of the new checks and of the word-wise test are run besides
those of rule 6.

**Before the timing, on these binaries.** The short bound again, `packed8` against `e122-v1`
(`raw/bound-reviewed-times.csv`): 0.487 s against 0.418 s, median of the paired ratios 0.857 (0.849 to 0.862); query
18's results at SF10 are equal. The first run of the comparisons had 4 failures in two tests that expected a condition
to move beside one with `%`: DuckDB counts `%` as able to throw, so both now stay. The tests were corrected and extended
(`having.txt`, no source file changed): 494 comparisons ok, 0 failures, and each of 16 deliberate faults is caught
(`raw/faults.txt`).

1. Query 18, in a run of its own with `research/run_gate.sh`, mode `each` (every round starts `packed8` and the three
   new layouts), 20 rounds of 2 executions with 1 thread and 39 rounds of 10 with 16; each layout is judged against
   `packed8` with `query_gate judge`, one layout per call. With 1 thread every layout is faster with its whole 95 %
   interval below 1, and the geometric mean of the three estimated ratios is at most 0.97. With 16 threads the mean of
   the three estimates is not above 0 (not slower).
2. Every TPC-H query passes the per-query gate at both thread counts (`plan-gate.csv`, the new layouts taking turns
   against `packed8`): at most 2 % (1 thread) or 3 % (16 threads) slower, and a verdict. No exception.
3. TPC-H total at most 1.005 with both thread counts: per layout the median over the complete rounds of the ratio of the
   summed query times, then the median of the layouts.
4. No shape more than 1.5 % (1 thread) or 3 % (16 threads) slower: median of the new layouts against the median of the
   old ones, per layout the 20 % trimmed mean of the paired ratios to `packed8`; the ten shapes of `run_shapes.sh`, all
   six binaries in each round, 12 rounds with 1 thread (2 executions), 30 with 16 (10).
5. Peak memory of query 18 at most 4 % higher: median of three runs per layout and thread count, each new layout against
   the old one with the same padding. Queries whose plan changes are measured too and only reported.
6. On the source as measured: all comparisons of the extension equal to DuckDB, under ASan and UBSan with 0 failures;
   ThreadSanitizer 0 reports with a control that does report; all deliberate faults caught, the nine of E118 and the two
   of E121 (`state_not_read`, `state_bound_lowered`); the daily gate and the linter clean; clang-tidy on the changed
   extension files without a new finding. These may run after the timing, before the verdict.

All hold: kept. Otherwise rejected. No rule, plan or verdict changes after the timing.

## Results (2026-12-30): all six rules hold, kept

Rules 1 to 5 are evaluated by `raw/rules.py`; its output is `raw/timing/rules.txt`.

| Rule | Result | Limit |
|---|---|---|
| 1, query 18, 1 thread, three layouts | -14.89 / -14.92 / -14.94 %, intervals within -15.09 to -14.70 % | below 1 |
| 1, geometric mean, 1 thread | 0.8508 | 0.97 |
| 1, mean of the estimates, 16 threads | 0.9559 (-5.16 / -4.62 / -3.44 %) | 1.0 |
| 2, per-query gate | no objection in 44 verdicts | none |
| 3, TPC-H total, 1 / 16 threads | 0.9903 / 0.9921 | 1.005 |
| 4, largest shape ratio, 1 / 16 threads | 1.0013 / 1.0082 (`dense_orders_three_columns`) | 1.015 / 1.03 |
| 5, peak memory of query 18 | at most 0.9998; only query 18 has a changed plan | 1.04 |
| 6, checks | hold, see below | |

Discarded and repeated starts: 0 in the run of query 18, 12 in the shapes, 32 in TPC-H (`raw/timing/*/discarded.csv`).

Rule 6, on the measured source (`raw/checks/`): 494 comparisons ok with 0 failures under ASan and UBSan and under
ThreadSanitizer, which gives 0 reports; the control without a lock in `physical_unchained_join.cpp` gives 41; all 16
deliberate faults are caught (`raw/faults.txt`); the daily gate passes (162 tests) and the linter is clean; the static
analysis of the four changed extension files has no finding before or after.

The measured source is published as the first commit on top of E120 on `exp/e122-source`, together with the source of
E118 and E121. The hashes 30fc991 and 9f06483 above exist only in the local history. Without the change of E120, the
sources in `src` and `duckdb_extension/src` of that commit are those of 30fc991.

### Confirmation on top of E120 (2026-12-31), reported only

E120 was merged after the baseline was fixed. One build each of main with E120 and of the same plus E122, query 18 at
SF10, 7 rounds of 3 warm executions in alternating order (`raw/confirm/`, no discarded start). It does not change the
verdict.

| Threads | main | main + E122 | Judged change (95 % interval) |
|---|---|---|---|
| 1 | 490.4 ms | 420.1 ms | -14.36 % (-14.67 to -14.14 %), on time |
| 16 | 72.1 ms | 71.5 ms | +0.36 % (-4.47 to +4.46 %), on cycles, imprecise |

The gain with 1 thread stays. With 16 threads these 7 rounds resolve no difference: the interval is wider than the
3 % limit on both sides. The medians in the table differ by -0.7 %, the paired estimate of the summary tool is -0.13 %,
and the median of the ratios per round is +2.4 % (`summary-confirm.txt`).

### The merged and the final source (2026-12-31)

**Merged source** (ab6da31, main with E120 plus E122): all comparisons under ASan, UBSan and assertions, 494 ok with 0
failures (`raw/checks/merged.txt`). The 7 rounds with 16 threads above decided nothing, so query 18 was timed again with
the 39 rounds of 10 executions of rule 1 (`raw/confirm16/`): **-3.66 % (95 % interval -5.09 to -2.19 %)**, 69.4 ms to
66.8 ms, no discarded start. Reported only; the verdict stays.

**A projection that can throw** (review finding). A condition moved below a narrowing cast of the sum took the failing
groups away from the cast. With default settings DuckDB pushes the filter below such a projection itself and raises no
error with or without the extension; with `filter_pushdown` disabled DuckDB raised a Conversion Error and ab6da31
returned rows. 5bc6b97 moves no condition below a projection with an expression that can throw, as for a volatile one.
On it: query 18 still has `Group Conditions: 1` at SF0.1 and SF10; no expected count changed; the comparisons give 498
ok with 0 failures, also under ASan and UBSan; the build without the check (ab6da31) fails `error_in_projection` with 1
and 8 threads. ThreadSanitizer and the timing were not repeated: the change is in the planner, the operator's code is
the same.
