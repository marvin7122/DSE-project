# E099: fewer locked instructions in the dense aggregation (idea 62)

Status: in progress. The question, the expectations and the rules were written before the first measurement.

## Question

The dense aggregation (E081) lets all threads add to the same arrays with atomic operations: per run of equal keys a `lock or` on the bitmap of the groups, a
`lock xadd` on the sum and, for a sum, a test and `lock or` on the bitmap of the values. E098 found that 65 % of the samples of `Sink` follow these
instructions, and that `Sink` takes 34 % of query 18 and 4.6 % of the CPU time of TPC-H with 16 threads (bound: about 3 % of TPC-H, 22 % of query 18). How much
of this can a correct design remove, for any order of the input?

## Method

1. Exact bound: a throwaway binary with plain additions and plain writes instead of atomic ones. Its results can be wrong; it is never committed. Query 18, 13
   and 15 and TPC-H with 16 threads. If query 18 gains less than 5 %, the experiment stops here.
2. At most three variants of a correct design. In query 18, `lineitem` is stored in the order of `l_orderkey`: a thread sees long sorted stretches (a row group
   of 122'880 rows), and only the keys at the edges of a stretch can reach another thread. This must be found out while the query runs, not assumed: the input
   of the operator can have any order.
3. Measurement as in E096: baseline `bin/packed4` (the current source) and a copy of it as control, rounds rotated, 6 rounds for shapes, TPC-H 16 rounds with
   16 threads (valid if the control is within 0.99 to 1.01, one repeat if not) and 4 rounds with 1 thread.

## Expectations

| | bound (plain operations) | correct design |
|---|---|---|
| query 18, 16 threads | 10 to 22 % less time | 8 to 18 % less |
| query 18, 1 thread | - | 5 to 20 % less |
| queries 13 and 15, 16 threads | 0 to 5 % less | -2 to +2 % |
| TPC-H, 16 threads | 1 to 3 % less | ratio 0.98 to 1.00 |
| shapes (no dense aggregation) | - | unchanged |
| peak memory of query 18 | - | within +5 % |

## Rules (fixed before the first measurement)

- (a) Query 18 gains at least 5 % with 16 threads.
- (b) Queries 13 and 15 and all shapes lose at most 2 %, or at most the difference of the control, with 1 and with 16 threads.
- (c) The TPC-H ratio to the baseline is at most 1.00 with 16 threads and at most 1.01 with 1 thread.
- (d) The peak memory of query 18 rises by at most 10 %.
- (e) All comparisons with DuckDB, the daily gate, and the runs with the address, undefined-behaviour and thread sanitizers are clean.
