# E120: E113's filter judged by a rule that the measurement resolves

**State: rules committed after the A/A pilot and before any candidate was timed.**

## Question

E119 rejected E113's filter on the compile-time join type by two 16-thread cases of 15 to 35 ms. In one of them a
byte-identical copy of the baseline was itself 3.8 % slower against a limit of 5 %. Does the same source keep its gain
and stay within the same limits when every case is measured precisely enough?

## Change

None to the source: the binaries of E119 (`e119-r1` to `r3`, three code layouts) against those of its baseline
(`e116-f1`), whose sources are those of main.

## Rules

**This is the last trial of this source.** If a query is over its limit, or without a verdict at the cap, or another
rule below fails, the filter is dropped for good and `e108/data.duckdb` on the server can be deleted.

Stage 1: all 88 queries of E113's stage 1 (64 cases with two key columns, the ten shapes, TPC-H Q9 and Q20, each with 1
and 16 threads), none dropped, all data fresh, measured by the per-query gate (`research/PROTOCOL.md`):

- A round starts the baseline and one layout of the candidate next to each other; several executions per start, timed
  in microseconds; per query the 20 % trimmed mean of the paired log ratios with a bootstrap interval.
- Limits, E113's numbers, the same with 1 and 16 threads: 3 % in group (a) (cases with 0 to 50 % matching,
  `sparse_ten_percent_match`, Q9, Q20), 5 % in group (b) (all others). A verdict needs an interval half width of at
  most half the limit. E113's exception for cases in which the copy differs from the baseline is gone.
- Judged by time only: the cycles of a whole start hold the start of the process too, which would shrink the change of
  a short query.
- Rounds are planned from the A/A pilot (`raw/pilot.sh`), at least 20, and extended by the width of the interval only;
  the cap is 100 rounds with 1 thread and 1000 with 16.
- Required: geometric mean of the ratios at most 0.90 in group (a) and at most 1.02 in group (b), with 1 and with 16
  threads; every query within its limit; peak memory at most +4 % in every case (3 processes); every result equals
  DuckDB's.

Stage 2 only if stage 1 holds, as in E119 (`raw/stage2.sh`): no shape more than 1.5 % (1 thread) or 3 % (16 threads)
slower across the layouts, `sparse_ten_percent_match` not slower at all beyond the baseline's spread, TPC-H by the
per-query gate with no objection and a total of at most 1.005. Then ASan with UBSan, and TSan with a control, on this
source.

## A/A precision

`raw/pilot/` (with `judge-aa.txt`), `raw/plan-stage1.needs`: the baseline against a byte-identical copy, 20 rounds of all
88 queries. Under the limits above, 1 thread is precise enough after 20 rounds in all 44 queries (at most 21 rounds asked
for). With 16 threads 23 of 44 intervals are too wide after 20 rounds, mostly probes of 15 to 40 ms: the copy differs by
up to 4.4 % (interval +0.6 to +6.8 %), and
the widest case (`narrow-18-629145-0`) asks for 406 rounds. That is above the cap of 400 of E117, so the cap with 16
threads is raised to 1000 here, before any candidate is timed; the number of executions per start is unchanged. Rounds
are cheap for exactly these queries. Stage 1 takes about 110 minutes by the plan, more with extensions.
