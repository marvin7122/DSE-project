# E128: TPC-DS SF 10, ours against DuckDB (diagnosis, no source change)

Status: designed.

## Question

So far only TPC-H (SF 10) and ten self-made join shapes were measured. On the TPC-DS queries: does our join take the
plans, are the results right, in which queries is it slower than DuckDB's own join, or gains little although joins
dominate, and why? The aim is new ideas for a faster join.

## Method (written before anything is timed)

- Data: TPC-DS SF 10 and the 99 texts of `tpcds_queries()`, written once by a DuckDB of the same version with its
  `tpcds` extension linked in. The timed binaries only read the database file.
- Binary under test: `packed11` (main with E125 and E127). Scripts are developed with `packed10`; its times are no
  results. As in E124, DuckDB and ours are the same binary: a wrapper turns `unchained_join` and `unchained_aggregate`
  off; ours has both on.
- Correctness first: all 99 queries, 1 and 16 threads, ours against DuckDB, output as sorted CSV lines, compared
  exactly (as `compare_joins.sh`). Every difference gets a reason: floating-point columns (relative difference at most
  1e-9, and the order of the additions differs), or a `LIMIT` under an order that is not unique (then the query without
  `LIMIT` must give equal sorted results). DuckDB against itself shows which queries vary without our operators. A wrong
  result stops the experiment.
- Coverage: from `EXPLAIN (FORMAT json)`, per query the joins in total and in our operators, and the reason for every
  other join (operator, join type, condition, key type).
- Timing: `research/run_gate.sh` in mode `each` (both binaries next to each other in every round, rotating and
  reversing order, 16 threads pinned, one process per start, 1 cold and then counted executions, disturbed starts
  repeated). 7 rounds; 2 counted executions with 1 thread and 5 with 16. If the pass of the correctness check shows
  that this needs more than about 3 hours under the lock, the counted executions are reduced first, to 1 and 3, then the
  rounds to 5.
- Per query: ours / DuckDB as the 20 % trimmed mean of the paired ratios with its 95 % bootstrap interval
  (`bench/query_gate.cpp`). Totals: median over the rounds of the ratio of the summed times; also the geometric mean of
  the per-query ratios. Queries without a replaced join and without a dense aggregation are listed apart: both sides
  run the same code, so they show the noise.
- More rounds (up to 14 more) only for queries whose interval includes 1 and whose time is large (DuckDB at least
  200 ms with 1 thread, 30 ms with 16). Budget: about 4 hours under the lock in total.
- "Slower" means the whole interval lies above 1. "Gains little although joins dominate" means ratio above 0.95 and
  DuckDB's joins take at least a quarter of the cycles of the query.
- Profile (`perf`, as E112) of 5 to 8 queries: the slower ones beyond noise and those with the most time in our
  operators. Named are the function, its share and the property of the data.
- Ideas: at most six, each with an upper bound from the profile, effort, and whether TPC-H would profit. "No new idea is
  worth it" is a valid result.
