# E127: a right join reads its one key column directly, and the dense aggregation adds plainly with 1 thread

Status: designed. This file is committed before anything of E127 is timed.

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
