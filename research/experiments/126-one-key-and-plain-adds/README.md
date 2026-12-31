# E126: bounds of two small ideas of E124 (throwaway code, no source change)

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
