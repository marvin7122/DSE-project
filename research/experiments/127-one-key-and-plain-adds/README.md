# E127: a right join reads its one key column directly, and the dense aggregation adds plainly with 1 thread

Status: measured, both parts kept. The sections up to "Run details" were committed before anything of E127 was timed.

## Question

E126 bounded two ideas with throwaway code: query 21 took 3.9 % less time with A, and queries 18 and 13 took 3.4 % and
3.2 % less with B, all with 1 thread. Does final source of each part keep its gain, and does it cost no other query?

## Design

- A: the right semi and anti join builds its probe tuples directly from its probe key column if the column cannot hold
  NULL (flat, constant and dictionary vectors). A column that can hold NULL is read into `PackedKeys` as before. The
  function that reads the keys returns them only in that second case, so that the code for the rows without a key can
  reach `PackedKeys` only if it was filled. The second part of the throwaway, one pass in `PackedKeys::read_chunk` for a
  flat column without NULL, is left out: in the profile of E126 the function that held the pass had 0.14 % of the
  samples of query 21 (`126-one-key-and-plain-adds/raw/paths.log`).
- B: an aggregation whose global state is made while the scheduler has exactly 1 thread adds every chunk under a mutex
  with plain additions, otherwise with atomic additions. The choice is fixed per aggregation. Plain additions are member
  functions of `LockedAdditions`, which holds a mutex for as long as it exists. The bitmap adds atomically unless it
  is given such an object, so the filters of the scans, which add from several threads, are unchanged.

## Final measurement (fixed)

Three code layouts of one binary with both parts (`e127-r1` to `e127-r3`, as in E120 and E125) against `packed10`, with
`packed10-control` beside them, 1 and 16 threads, `research/run_gate.sh`. A runs only in queries 4, 20 and 21, and B
only in queries 13, 15, 17 and 18, so each part is judged by its own queries.

- A is kept if query 21 with 1 thread has an upper 95 % limit of at most 0.985 in each layout, and queries 4 and 20 raise
  no objection of the per-query gate.
- B is kept if queries 18 and 13 with 1 thread each have an upper limit of at most 0.985 in each layout, and queries 15
  and 17 with 1 thread and queries 13, 15, 17 and 18 with 16 threads raise no objection.
- Both: no objection of the gate for any other of the 22 TPC-H queries, shapes at most 1.015 (1 thread) and 1.03 (16),
  TPC-H total at most 1.005 (1 and 16 threads), peak memory at most 4 % more per query, all comparisons ok, and no ASan,
  UBSan or TSan report about code of this project.
- If one part fails its own rule, that part is removed, and the remaining source is measured afresh. More rounds depend
  on the width of the intervals only.

## Before the final measurement

The daily gate, `compare_joins.sh` in Release, with ASan and UBSan and with TSan, deliberate faults that the new
comparison cases must catch, and a short bound of queries 21, 18 and 13 with 1 thread against `packed10` (about 7
alternating starts). The bound only shows whether the gain of E126 survived in the final source; it decides nothing.

## Run details (added before any timing of the final measurement)

Source: commit 1a842b4, reviewed and accepted without changes. The points below fix how the rules above are evaluated.

- Every round starts `packed10`, one layout (`run_gate.sh`, mode `layouts`: the layouts take turns) and
  `packed10-control`. The script copy in `raw/` adds only the copy to each round; the copy's pairs do not count as rounds
  of the candidate and it decides nothing.
- Plans: TPC-H as `117-query-gate` (`plan-gate.csv`), except queries 13, 18 and 21 with 1 thread, which get 60 rounds
  instead of 20, so that each layout alone has 20. Shapes: 36 rounds of 2 executions (1 thread) and 90 of 10 (16
  threads), judged by time with the limits 1.5 % and 3 %. More rounds by `query_gate more` (caps 100 and 400).
- "In each layout": `query_gate judge` with one layout per call; the upper limit of the slowdown is at most -1.5 %.
- "Raises no objection" and the other TPC-H queries: the gate over the three layouts together.
- Shapes and TPC-H total: as in E120 and E122, the median of the three layouts (shapes: the 20 % trimmed mean of the
  paired ratios per layout; total: the median over the complete rounds of the ratio of the summed times). The values of
  the single layouts are reported too.
- Peak memory: the median of 3 runs per TPC-H query, thread count and binary; every layout against `packed10`.

## Results: A kept, B kept

Three layouts of the source of 1a842b4 against `packed10`; `raw/timing/rules.txt` holds every criterion. Slowdowns are
negative when the candidate is faster.

Reach: A runs only in TPC-H queries 4, 20 and 21. B runs only in queries 13, 15, 17 and 18, and only with 1 thread. With
16 threads the intervals of queries 13 and 18 include 0, as expected.

| Criterion | Result | Limit | |
|---|---|---|---|
| A: query 21, 1 thread, layouts r1 / r2 / r3 | -5.00 / -5.02 / -4.97 %, upper limits -4.69 / -4.39 / -4.43 % | upper at most -1.5 % | holds |
| A: queries 4 and 20, 1 / 16 threads | q4 +0.07 / -0.35 %, q20 +0.10 / +1.78 % | no objection | holds |
| B: query 18, 1 thread, three layouts | -3.54 / -3.56 / -3.60 %, upper limits -3.41 / -3.42 / -3.32 % | upper at most -1.5 % | holds |
| B: query 13, 1 thread, three layouts | -3.30 / -3.41 / -3.24 %, upper limits -3.19 / -3.25 / -2.98 % | upper at most -1.5 % | holds |
| B: queries 15 and 17, 1 thread | -0.35 / +0.19 % | no objection | holds |
| B: queries 13 / 15 / 17 / 18, 16 threads | -0.88 / -0.16 / +0.16 / +0.23 % | no objection | holds |
| Every other query | no objection; 0 of 44 verdicts object in all | none | holds |
| Shapes, median of the layouts, 1 / 16 threads | at most +0.25 / +0.43 % | 1.5 / 3 % | holds |
| TPC-H total, median of the layouts, 1 / 16 threads | 0.9892 / 1.0013 | 1.005 | holds |
| Peak memory, 132 cells | largest 1.0079 (query 2, 16 threads) | 1.04 | holds |
| Comparisons and sanitizers | see below | | holds |

- The single layouts of the TPC-H total: 0.9890 / 0.9892 / 0.9903 with 1 thread (7, 7, 6 complete rounds) and 0.9890 /
  1.0113 / 1.0013 with 16 (8 each). `r2` alone is above 1.005 with 16 threads; the rule takes the median. The copy of
  `packed10` is at 1.0011 / 1.0034.
- Query 20 with 16 threads: +1.78 % (+0.53 to +3.40 %). The byte-identical copy is at +1.68 % (+0.39 to +3.20 %) in the
  same rounds.
- Query 21 with 16 threads, which no rule names: -2.93 % (-4.40 to -1.57 %), the copy +0.39 %.
- The bounds of E126 were -3.9 % (query 21), -3.3 % (18) and -3.2 % (13); the final source gains 5.0, 3.6 and 3.3 %.

### Run

17:37 to 22:31 server time (UTC): shapes, TPC-H, memory, without an abort. 14 starts of the shapes and 66 of TPC-H were
discarded and repeated (`raw/timing/*/discarded.csv`). `query_gate more` extended query 16, 2 and 7 with 16 threads (to
81, 55 and 107 rounds) and `sparse_text` with 1 thread (to 61), by the width of the intervals.

One correction of the evaluation scripts after the data, without a change of a rule or a plan of the measurement: the
first form judged one layout with the carried out plan, which names 60 rounds for queries 13, 18 and 21 with 1 thread.
A layout has 20 of these pairs, so the judge gave no estimate. `raw/judge.sh` now judges a single layout with 20 rounds
for the three queries (`raw/timing/plan-tpch-per-layout.csv`), as "Run details" says each layout has. For the same
reason `judge-shapes-e127-r*.txt` hold no estimates; the shapes are decided by `summary-shapes.txt`.

### Checks

On the frozen source, binaries `e127-r1` to `r3` (`raw/checks/`, `raw/final-checks.sh`): `compare_joins.sh` with `r1`
516 ok and 0 failures (`raw/checks/release-r1.txt`); the same under ASan with UBSan and under TSan, with no report; every TPC-H query and shape with 1
and 16 threads gives the result of `packed10` with each layout (192 cases); a dense aggregation on 16 threads under TSan
gives no report (the line "dense aggregate in plan 0" in `final-checks.log` is a wrong search pattern of the script; the
plan has the operator). The daily gate passed (175 tests) and the commit hooks with clang-tidy.

Deliberate faults (`raw/faults.sh`, `raw/tsan16.sh`, `raw/mutate.py`):

| Fault | Caught by |
|---|---|
| A: the NULL check is skipped | 30 failed comparisons, among them all 8 new key types |
| A: the list of rows is ignored | 24 failed comparisons, among them the new ones and TPC-H 4, 20 and 21 |
| B: a lost carry | 32 failed comparisons |
| B: plain additions on 16 threads behind a mutex of one thread | TSan, 13 reports; the run was stopped after them |

The first race run in `raw/checks/faults.log` has no report because its query did not switch the dense aggregation on;
`raw/checks/tsan16.log` is the corrected one. The faults ran before a `const` was added to one local variable; the
binary `r1` is byte-identical to the one of the source without it.

### Files

`raw/timing/` (`times.csv`, `cycles.csv`, carried out `plan.csv`, `judge-*.txt`, `summary-*.txt`, `memory.csv`,
`rules.txt`, `environment.txt`), `raw/bound/` (the short bound before the final measurement: query 21 0.946, 18 0.961,
13 0.965), and the scripts of the checks and the measurement in `raw/`.

## Together with E125

E125 reached `main` after the source of E127 was frozen. `main` was merged into the branch (merge commit 90d62ee); no
source file was changed on both sides. The results above are those of the source without E125.

Timing check of the merged source, written before it runs: `packed11` (the merged source) against `packed10`, with
`packed10-control` beside them, 10 rounds with the binaries in alternating order, 3 counted executions per start:
`dense_three_columns` with 1 and 16 threads and queries 21, 18 and 13 with 1 thread. It only shows whether the gains of
E125 and E127 survive together. It decides nothing else. A gain below half of the measured one is a reason to stop and
report: a ratio above 0.88 (`dense_three_columns`, E125 measured about 0.76 and 0.75), 0.975 (query 21), 0.982
(query 18) or 0.983 (query 13).

### Result (`raw/merged/`): both gains survive

Checks of the merged source (`raw/merged/merged.sh`, `merged.log`): `compare_joins.sh` 552 ok and 0 failures in Release
(`checks/release.txt`), with ASan and UBSan and with TSan (498 of the common base, 36 more from E125, 18 more from
E127). No sanitizer report; TSan's report files hold only the matched suppression of DuckDB's own list. The
dense aggregation on 16 threads under TSan has `Dense Aggregate` in its plan and no report. The daily gate passed (181
tests).

| Query, threads | `packed11` / `packed10`, median of 10 rounds (smallest to largest) | copy of `packed10` | measured before |
|---|---|---|---|
| `dense_three_columns`, 1 | 0.760 (0.742 to 0.770) | 1.003 | about 0.76 (E125) |
| `dense_three_columns`, 16 | 0.744 (0.730 to 0.762) | 1.012 | about 0.75 (E125) |
| query 21, 1 | 0.957 (0.918 to 0.989) | 1.000 | 0.950 (E127) |
| query 18, 1 | 0.964 (0.957 to 0.972) | 0.999 | 0.964 (E127) |
| query 13, 1 | 0.968 (0.965 to 0.971) | 0.999 | 0.967 (E127) |

No start was discarded.
