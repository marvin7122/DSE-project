# E128: TPC-DS SF 10, ours against DuckDB (diagnosis, no source change)

Status: done (diagnosis, no source change).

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

## Results

Binary `packed11` (`raw/environment-main.txt`), 99 queries, 7 rounds, 2 counted executions with 1 thread and 5 with 16.
Times are sums of the medians of the starts.

| Ours / DuckDB | DuckDB ms | Ours ms | Total | Geometric mean | Faster / slower / interval holds 1 |
|---|---|---|---|---|---|
| 1 thread, 99 queries | 38685 | 36978 | 0.957 | 0.919 | 73 / 13 / 13 |
| 1 thread, 96 with an operator of ours | 36338 | 34630 | 0.954 | 0.916 | |
| 1 thread, 3 without (noise check) | 2345 | 2348 | 1.001 | 0.997 | |
| 16 threads, 99 queries | 5851 | 5275 | 0.902 | 0.876 | 67 / 7 / 25 |
| 16 threads, 96 with an operator of ours | 5649 | 5073 | 0.900 | 0.873 | |
| 16 threads, 3 without (noise check) | 211 | 207 | 0.992 | 1.001 | |

- The counts of faster and slower queries include the further rounds (`raw/judge.txt`); the totals are from the 7 rounds.
- The queries without our operators (9, 28, 41) are at 0.989 to 1.001 with 1 thread. With 16 threads query 9 has the
  interval 0.93 to 1.10, so single queries below about 100 ms are not resolved better than about 10 % with 16 threads.
- Largest gains, 1 thread: query 50 0.32, 24 0.39, 64 0.45, 93 0.51, 31 0.59.
- Per query: `raw/results.csv`.

### Correctness

All 99 queries with 1 and 16 threads give the same sorted output with ours and with DuckDB, except query 39 with 16
threads: 187 of 2434 lines differ in floating-point fields only (`stddev_samp / avg`), by at most 4.3e-16 of the value.
DuckDB alone gives 6 different outputs in 6 runs of that query. No difference comes from a `LIMIT` under a non-unique
order. Query 17 returns no row at this scale factor, so it checks little. No run failed (`raw/correctness.txt`).

### Coverage

613 joins without the 41 cross products; 492 (80 %) run in our operators. 96 queries have at least one of ours, 45 have
all their joins in ours, queries 9 and 28 have no join and query 41 none of ours (`raw/coverage.csv`). The dense
aggregation appears 3 times.

The other 121 joins, by what blocks them (a join with several reasons is counted once, with all of them):

| Reason | Joins |
|---|---|
| Text key (alone / with other reasons) | 26 / 28 more |
| Mark join | 11 alone, 7 with a text or computed key |
| Condition on expressions (`OR` of ranges, `CASE`, subquery value) | 10 alone, 13 with a text key or NULL-equal keys |
| `RIGHT` outer join (sales with returns, two keys) | 10 |
| Nested loop (no equality) | 8 |
| `<>`, `<` or `>=` besides the keys | 6 |
| Computed key (`week - 53`, `substring`) | 4, and 8 with a text key or mark join |
| `LEFT`, `FULL`, `ANTI`, `SINGLE` join | 4, 2, 4, 1 |
| `RIGHT_SEMI` / `RIGHT_ANTI` with several keys | 3 |
| Keys where NULL equals NULL (`INTERSECT`) | 2 alone, 9 with other reasons |

The rows overlap in their "with" parts; `raw/coverage.py` prints the exact combinations.

### Where we lose

1 thread, ours / DuckDB; ms are the excess of ours over DuckDB. Functions from `raw/profile.txt` (share of ours' cycles
of the query), operators from `raw/operator-times.txt`.

| Query | 1 thread | 16 threads | Excess ms | What the profile shows | Property of the data |
|---|---|---|---|---|---|
| 99 | 1.915 | 1.60 | 99 | `Hash<string_t>` 15 % (DuckDB 4 %), `StringCompress` 9 % (0 %), `EmptyString` 6 % | 2.9 million rows join with 10, 20 and 24 rows of text and are grouped by these texts |
| 62 | 1.544 | 1.20 | 45 | `EmptyString` 9 %, tuple gather 4 %; our lookup is cheaper than DuckDB's | as 99 |
| 22 | 1.311 | 1.04 | 315 | `Hash<string_t>` 21 % (8 %); our join on `item` 146 ms (DuckDB 29), grouping 770 ms (568) | 26 million rows take four text columns of 102,000 items, then `ROLLUP` over them |
| 2 | 1.234 | 1.10 | 70 | string comparison 26 % (18 %), `RowSegments::read_addresses` 4 %; join 53 ms (22) | 21 million rows take the weekday name of a date and test it in seven `CASE` |
| 59 | 1.154 | 1.10 | 112 | string comparison 16 % (12 %), join 78 ms (34), projection 302 ms (233) | as 2, 29 million rows |
| 57, 47 | 1.146, 1.124 | 1.06, 1.00 | 40, 66 | `Hash<string_t>` 19 % and 10 % (6 % and 4 %), tuple gather | texts of item, store, call center as group keys |
| 39 | 1.067 | 0.99 | 11 | `Hash<string_t>` 8 % (0 %) | warehouse name as group key |
| 70, 61, 67, 43, 78 | 1.009 to 1.033 | at most 1.019 | 2 to 60 | 43 sums weekday sales as 2 does (not profiled); 78 is dominated by joins that are DuckDB's; 61 and 67 not explained | |

The cause in all but the last row: DuckDB's perfect hash join returns the build columns as dictionary vectors
(`perfect_hash_join_executor.cpp`, `result_vector.Dictionary(...)`), so that a text is hashed, compressed or compared
once per build row and the join copies nothing. Our join copies every build value into a flat vector, and everything
above it works on each row. This is read from the profile and the source; no throwaway has proven it.

Joins dominate but we gain little (ratio above 0.95): only query 78 has a quarter of DuckDB's cycles in join functions
(24 % with 1 thread, 28 % with 16). By operator time, which the method did not name, also queries 5 (39 %), 75 (33 %),
69 (29 %) and 70 (26 %). In 5, 75 and 78 the expensive joins are `RIGHT`, `RIGHT_ANTI` and `LEFT` joins on two or three
keys, which stay with DuckDB.

Most time in our functions: queries 14 (11 % of its cycles) and 23 (5 %), dense lookups, and 64 (28 %), the bucket
table. We are faster than DuckDB there (0.86, 1.01, 0.45). Over all 99 queries our functions take only 3.4 % of the
time with 1 thread (cycle shares of `raw/operators.csv` weighted by query time), so a faster probe alone gains at most that.

## Ideas

Bounds are measured times with 1 thread out of 36,973 ms of ours, not measured changes.

| Rank | Idea (number in `TECHNIQUES.md`) | Upper bound | Effort | TPC-H |
|---|---|---|---|---|
| 1 | 80: for a build side with unique dense keys, keep the output columns as vectors and return dictionary vectors, as DuckDB's perfect hash join | 846 ms (2.3 %) of excess in the slower queries, 42 ms (0.8 %) with 16 threads; queries that we win today may gain too, not bounded | medium | small: no query is slower; nation names in 5, 7, 8, 9 would profit, not measured |
| 2 | 81: several keys in `RIGHT_SEMI` and `RIGHT_ANTI` | 370 ms (1.0 %), all in query 78 | medium | no |
| 3 | 82: `LEFT` and `RIGHT` outer joins, including several keys | 510 ms (1.4 %): queries 78, 75, 5, 80 | high | query 13 only, one key |
| 4 | 83: keys where NULL equals NULL in inner and semi joins | 387 ms (1.1 %), all in query 14 | medium | no |

The bounds of 81 to 83 are the whole time that DuckDB spends in these joins; we would gain only a part of it.

Not worth it: text keys (all such joins together 161 ms, their inputs are small results of subqueries), `FULL` joins
(182 ms in queries 97 and 51, effort high), conditions on expressions (135 ms, 92 of them in query 72), a faster probe
(idea 73 and similar).

## Limits

- One machine, one scale factor. The data come from DuckDB's generator; its skew is not that of real data.
- The profile samples flat, without call chains: string work in DuckDB's operators above a join is attributed to the
  join by comparing both sides, not measured per caller.
- Operator times are from one run per query and side.
- With 16 threads, the intervals of queries 5, 9, 80 and 88 are wider than 6 % after 21 rounds.
- Memory was not measured.

## Deviations from the method

- The profile and `EXPLAIN ANALYZE` cover all 99 queries on both sides, not only 5 to 8.
- The further rounds (14, for 17 pairs of query and thread count) were pooled with the first 7 (`raw/judge-pooled.txt`).
- "Gains little" was also judged by operator time.
- A first start of the timing script stopped before any result, because its wrapper for DuckDB was wrong.

## Files

`raw/data.sh` with `queries.py` (data), `correct.sh` with `differences.py`, `coverage.py`, `timing.sh` with
`results.py`, `profile.sh` with `operators.py`, `operator_times.py` and `profile_diff.py`. The gate is
`research/run_gate.sh` with `bench/query_gate.cpp`.
