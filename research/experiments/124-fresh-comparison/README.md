# E124: the current extension against DuckDB, query by query, and its profile (diagnosis, no source change)

## Question

How fast is the current extension against plain DuckDB, query by query, and where does its remaining time go? E115,
E116, E120 and E122 were kept after the last comparison (E112: TPC-H SF 10 0.712 with 1 thread and 0.722 with 16, the
ten shapes 0.422 and 0.596, query 20 at 1.02).

## Method (written before anything is measured)

- Source: `main` with the accepted source of E122. One Release binary, `packed10`; `packed10-control` is a copy.
  All comparisons with DuckDB (`compare_joins.sh`: Release, ASan with UBSan, TSan) run first; a failure stops.
- DuckDB and ours are the same binary: a wrapper named `duckdb` turns `unchained_join` and `unchained_aggregate` off in
  the statements of `research/run_gate.sh`; ours has both on.
- 22 TPC-H queries (SF 10) and the ten shapes, 1 and 16 threads (16 pinned). `run_gate.sh` in mode `each` starts
  `duckdb`, `packed10` and `packed10-control` next to each other in every round, in rotating and reversing order; one
  cold and 2 (1 thread) or 10 (16 threads) counted executions per start. At least 20 rounds.
- Per query: ours / DuckDB as the 20 % trimmed mean of the paired ratios of the rounds with its 95 % bootstrap
  interval (`bench/query_gate.cpp`), time only. The half width must be at most 2 % (1 thread) or 3 % (16), written as
  limits of 4 % and 6 % in the plan. A query that misses this is measured afresh with `packed10` alone and more rounds
  (`query_gate more`, depending on the width only), and that run replaces its data. The copy shows the noise.
- Totals: the median over the rounds of the ratio of the summed query times (`query_gate summary`).
- Peak memory: largest resident set of one process per query, `duckdb` and ours, 3 runs.
- Profile of ours only, 16 threads and 1 thread, sampled as in E112 (cycles, DRAM fills, TLB misses; its
  `analyze_profile.py` and `classify.py`).
- Then at most five ideas from the profile, each with the measured time of the affected code.
- Every build and measurement holds the shared build lock for one build or one round and checks for a quiet machine.
