# E120: E113's filter judged by a rule that the measurement resolves

**Verdict: kept.** Both timing stages hold.
The comparisons with DuckDB under ASan with UBSan and under TSan on the final source are clean.
This is a new trial of E119's source, with rules fixed before its measurement: the verdict of E119 stands, and nothing of its data is used here. The
rules below were committed after the A/A pilot and before any candidate was timed, and they raise the cap of rounds with 16 threads from 400 to 1000.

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

## Stage 1: holds

`raw/stage1/`, `raw/stage1.log`; `result.txt` and `judge.txt` hold the verdicts. All 88 queries are within their limits, none is without a verdict, and all
256 checked results (the baseline and the three layouts) match DuckDB.

| rule | limit | candidate |
|---|---|---|
| (a) geometric mean, 1 / 16 threads | 0.90 | **0.768 / 0.805** |
| (b) geometric mean, 1 / 16 threads | 1.02 | 0.994 / 0.978 |
| queries over their limit or without a verdict | 0 | 0 |
| (c) largest peak memory ratio | 1.04 | 1.012 |

The largest slowdown of a query in (a) is +2.1 % (`wide-18-272629-0`, 16 threads, 128 rounds, interval +1.0 to +3.4 %, limit 3 %), in (b) +2.3 %
(`dense_orders_three_columns`, 16 threads, limit 5 %). The two cases that rejected E119, both with 16 threads:

| case | E119, median of 4 rounds | E120 | rounds | interval |
|---|---|---|---|---|
| `narrow-18-629145-0` (limit 3 %) | +3.6 % | -0.6 % | 406 | -1.4 to +0.2 % |
| `wide-18-251658-100` (limit 5 %) | +7.9 % | -1.1 % | 68 | -2.6 to +0.7 % |

`sparse_ten_percent_match` is 45.9 % faster with 1 thread and 32.1 % with 16; `sparse_duplicates`, which failed E113, is 0.7 and 5.0 % faster; TPC-H Q9
-0.1 / +0.7 % and Q20 +0.2 / +0.1 %.

## Stage 2: holds

`raw/stage2/`, `raw/stage2.log`. Ten shapes, median of three code layouts of each source, change against `e116-f1`; candidate minus baseline is within
1.5 % (1 thread) and 3 % (16 threads) for every shape. The largest increases are `sparse_text` +0.3 % with 1 thread and none with 16.
`sparse_ten_percent_match` is -46.0 and -32.3 % against the baseline's layouts. TPC-H by the per-query gate: no objection among 44 queries. The total is
1.0014 of the baseline with 1 thread and 1.0017 with 16 (median of the three layouts, limit 1.005; with 16 threads the single layouts are at 1.0017,
0.9976 and 1.0087).

## What the gain is and is not

The filter pays where keys miss: on the single joins and shapes above. TPC-H does not move in total, and Q9 and Q20 do not move either.

## Correctness

`raw/checks.sh`, `raw/checks.log`, `raw/sanitizers/`. ASan with UBSan and assertions: 410 of 410 comparisons with DuckDB, no failure. TSan: 410 of 410, no
report; the control without the build side's lock is reported (41 reports). The source is E119's: its mutant of the filtered search fails 11 comparisons
(`experiments/119-bucket-filter-again/`), and `extension_bench.cpp` compiled there. The published source differs from the measured one only in the
evidence lines of comments.

## Run

10:49 to 13:41 server time for stage 1, 13:41 to 16:12 for stage 2. The tool change that gives a query its own limit is in `bench/query_gate.cpp`
(`raw/limits.csv`).

