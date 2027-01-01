# E126: bounds of two small ideas of E124 (throwaway code, no source change)

Status: measured. Both ideas pass the go rule and are worth an implementation: query 21 takes 3.9 % less time with A,
query 18 takes 3.4 % less with B (both with 1 thread). No source change. The sections up to "Expectation" were written
before the first timing.

## Question

How much time can two ideas of E124 save at most? A (idea 73): a join with a single key column reads the column
directly instead of copying it into `PackedKeys`. B (idea 62, again): the dense aggregation adds without locked
instructions if only one thread fills it. This is a bound only: no final implementation and no decision to keep.

## Method (written before anything is timed)

- Source: `main` with the source of E122, which is the source of the baseline `packed10` of E124. One throwaway binary
  per idea, `e126-a` and `e126-b`; `packed10-control` is the byte-identical copy of the baseline.
- A: the only join that copies a single key column into `PackedKeys` is the right semi and anti join (the unchained
  join reads it directly already). The throwaway builds the probe tuples directly from a probe key column without NULL,
  and reads one flat key column without NULL in one pass instead of clearing and combining (build side, and the column
  of a second condition `IS DISTINCT FROM`). The patch prepared in E124 had only the second part and was not a bound of
  the idea.
- B: the patch prepared in E124 added without locks always, which is wrong with several threads. The throwaway chooses
  once per aggregation: if the database runs 1 thread, every chunk is added under a mutex of the aggregation with plain
  additions; with several threads the atomic additions are used as before. The mutex, not the thread count, guarantees
  that one thread at a time fills the table: plain additions happen only while it is held, whoever calls. The thread
  count only decides which of the two paths is taken.
- Before the timing: `compare_joins.sh` with each binary, equal results on the target queries, and evidence that the
  changed path runs in the target queries.
- Timing with `research/run_gate.sh` in mode `each` (baseline, throwaway and copy side by side in every round), one
  cold and 2 (1 thread) or 10 (16 threads) counted executions per start, at least 20 rounds.
  A: queries 21, 9, 5, 4, 3 and the shapes `sparse_one_column`, `sparse_duplicates`, `dense_duplicates`, 1 and 16
  threads. B: queries 18, 13 and 15 with 1 thread, 18 and 13 with 16 threads.
- Ratio throwaway / baseline as the 20 % trimmed mean of the paired ratios with its 95 % bootstrap interval, time only.
  The half width must be at most 1 % (1 thread) or 3 % (16 threads), written as limits of 2 % and 6 % in the plan;
  `query_gate more` adds rounds by the width only, never by the direction (caps 100 and 400).

## Where the changed code runs (plans of `packed10`, before the timing)

- A: right semi or anti joins are in queries 4, 20 and 21 only. Queries 5 and 9 have none: their `PackedKeys` time of
  E124 comes from joins on two key columns, which A does not change. They stay in the bound as unchanged controls, and
  query 20 is added because it runs the changed code.
- B: the dense aggregation is in queries 13, 15, 17 and 18. Query 17 is added with 1 thread.

## Go or no-go (fixed)

An idea is worth an implementation if a query that it targets (A: 21; B: 18 or 13) is faster with 1 thread by at least
1.5 % with a 95 % interval entirely below 1, and no other TPC-H query or shape of the bound is slower with an interval
entirely above 1.01.

## Expectation

- A: query 21 between 0 and 5 % less time (E124: at most about 10 %, the first read of the column from memory stays).
  All other queries unchanged; queries without a right semi or anti join do not run the changed code.
- B: query 18 with 1 thread 0 to 5 % less, query 13 0 to 3 % less, query 15 about unchanged; 16 threads unchanged.

## Checks (before the timing)

- `compare_joins.sh`: 498 comparisons with each binary, no failure (`raw/checks-summary.txt`). The first build of
  `e126-b` failed: the filters for the scans add to the same bitmap type from several threads. The throwaway was
  repaired (atomic addition is the default, so that the filters keep it) before that binary existed.
- Every timed query gives with every timed number of threads the same result as `packed10`, 24 cases
  (`raw/results-equal.txt`); `measure.sh` stops before the timing otherwise. Query 17 with 16 threads, which is not
  timed, was compared too (`raw/paths.log`).
- A runs (query 21, 1 thread, share of the samples): `add_column` 5.00 % to 2.51 %, `ExecuteInternal` of the right
  join 2.72 % to 0.06 %, the new `read_probe_tuples` 1.40 % (`raw/paths.log`). The rest of `add_column` is presumably
  the column of the second condition, for which the one pass applies only to a flat vector.
- B runs: the samples of queries 13, 15 and 18 are in `add_runs<1>` (plain) with 1 thread and in `add_runs<0>`
  (atomic) with 16 (`raw/paths-b.log`). The functions of the two paths have 37 and 2 instructions with a `lock` prefix;
  the 2 are 32-bit `lock xadd`, not additions to the 64-bit arrays. Query 17 spends almost no time in the aggregation.

## Results

Ratios are the 20 % trimmed means of the paired ratios with their 95 % bootstrap intervals; times are medians of the
counted executions. The copy is byte-identical to `packed10` and shows the noise.

### A: one key column read directly (`raw/judge-a-*.txt`)

| Query | Threads | `packed10` ms | `e126-a` ms | `e126-a` / `packed10` (95 %) | Copy / `packed10` (95 %) | Rounds |
|---|---|---|---|---|---|---|
| 21 | 1 | 739 | 705 | 0.961 (0.956 to 0.966) | 1.004 (1.001 to 1.009) | 20 |
| 4 | 1 | 278 | 277 | 0.998 (0.993 to 1.002) | 1.003 (0.997 to 1.006) | 20 |
| 20 | 1 | 281 | 280 | 0.996 (0.991 to 1.000) | 1.000 (0.996 to 1.004) | 20 |
| 3 | 1 | 260 | 259 | 0.998 (0.995 to 1.000) | 1.001 (0.998 to 1.004) | 20 |
| 5 | 1 | 278 | 278 | 1.000 (0.997 to 1.002) | 0.998 (0.995 to 1.002) | 20 |
| 9 | 1 | 648 | 649 | 1.000 (0.995 to 1.004) | 0.999 (0.994 to 1.003) | 20 |
| `sparse_one_column` | 1 | 506 | 506 | 1.001 (1.000 to 1.002) | 1.000 (0.999 to 1.001) | 20 |
| `sparse_duplicates` | 1 | 376 | 377 | 1.001 (0.999 to 1.003) | 1.001 (0.998 to 1.003) | 20 |
| `dense_duplicates` | 1 | 273 | 273 | 1.000 (0.997 to 1.002) | 0.999 (0.997 to 1.002) | 20 |
| 21 | 16 | 81.3 | 77.8 | 0.957 (0.937 to 0.976) | 0.981 (0.955 to 1.004) | 34 |
| 4 | 16 | 31.8 | 31.9 | 1.000 (0.977 to 1.024) | 1.004 (0.986 to 1.023) | 174 |
| 20 | 16 | 30.2 | 30.5 | 1.003 (0.979 to 1.024) | 1.005 (0.981 to 1.037) | 35 |
| 3 | 16 | 35.9 | 35.1 | 0.980 (0.963 to 0.997) | 0.982 (0.967 to 0.998) | 66 |
| 5 | 16 | 35.2 | 35.7 | 1.015 (0.994 to 1.041) | 1.010 (0.988 to 1.036) | 45 |
| 9 | 16 | 83.8 | 84.1 | 0.998 (0.989 to 1.004) | 1.002 (0.987 to 1.016) | 20 |
| `sparse_one_column` | 16 | 85.4 | 85.2 | 0.998 (0.991 to 1.005) | 0.997 (0.989 to 1.005) | 20 |
| `sparse_duplicates` | 16 | 66.4 | 66.0 | 0.996 (0.984 to 1.008) | 0.998 (0.991 to 1.009) | 20 |
| `dense_duplicates` | 16 | 43.8 | 44.0 | 1.001 (0.976 to 1.024) | 1.007 (0.988 to 1.024) | 32 |

### B: plain additions with 1 thread (`raw/judge-b-*.txt`)

| Query | Threads | `packed10` ms | `e126-b` ms | `e126-b` / `packed10` (95 %) | Copy / `packed10` (95 %) | Rounds |
|---|---|---|---|---|---|---|
| 18 | 1 | 422 | 408 | 0.967 (0.965 to 0.968) | 1.000 (0.998 to 1.002) | 20 |
| 13 | 1 | 807 | 781 | 0.968 (0.966 to 0.969) | 1.001 (1.000 to 1.002) | 20 |
| 15 | 1 | 179 | 178 | 0.994 (0.993 to 0.996) | 1.001 (0.998 to 1.003) | 20 |
| 17 | 1 | 304 | 302 | 0.997 (0.990 to 1.003) | 1.006 (1.000 to 1.012) | 51 |
| 18 | 16 | 65.7 | 65.2 | 0.992 (0.980 to 1.003) | 0.985 (0.972 to 0.991) | 20 |
| 13 | 16 | 87.6 | 88.2 | 1.004 (0.996 to 1.015) | 1.003 (0.979 to 1.023) | 20 |

## Verdict

- A: go. Query 21 is 0.961 with 1 thread (interval 0.956 to 0.966), below the 0.985 asked for. No query or shape of the
  bound has an interval entirely above 1.01. With 16 threads query 21 is 0.957, while the copy is at 0.981 (0.955 to
  1.004), so that figure is less certain than the one with 1 thread.
- B: go. Query 18 is 0.967 (0.965 to 0.968) and query 13 0.968 (0.966 to 0.969) with 1 thread. With 16 threads, where
  the additions stay atomic, both intervals include 1.
- Both were within the expectation (A 0 to 5 %, B 0 to 5 % for query 18, 0 to 3 % for query 13, which gained slightly
  more).

## Limits of the bounds

- A bounds only the column of the join key. The right join still copies keys and row numbers into its probe tuples,
  because the tables take such a list; the column of the second condition of query 21 is still copied into
  `PackedKeys`.
- Queries 5 and 9, named for A in E124, have no right semi or anti join; their `PackedKeys` time is that of joins on
  two key columns.
- B holds for `SET threads = 1` only, and the throwaway includes the cost of one mutex per chunk.
- Other work ran on the server between the rounds (the build lock is shared). A first timing run was
  stopped after about five minutes to add the result check to `measure.sh`; its data were deleted without being judged.

## Files

`raw/throwaway-a.patch`, `raw/throwaway-b.patch` (against `main`), `raw/build.sh`, `raw/paths.sh`, `raw/paths-b.sh`,
`raw/measure.sh`, `raw/plans.txt`, `raw/bound-a/` and `raw/bound-b/` (`times.csv`, the carried out `plan.csv`,
discarded starts), `raw/environment.txt`.
