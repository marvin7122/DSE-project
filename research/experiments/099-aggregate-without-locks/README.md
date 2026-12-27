# E099: fewer locked instructions in the dense aggregation (idea 62)

Status: stopped after the bound; query 18 gained only 3.1 % (median), below the 5 % of the rules. No source change. The question, the expectations and the rules were
written before the first measurement.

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

## Result: the bound (server, 2026-12-27, `raw/results/bound/`)

Throwaway `bound`: in `dense_groups.h`, `fetch_add` and `fetch_or` were replaced by a plain load, addition and store. Its `Sink` has 4 locked instructions
instead of 39, none of them in the code that adds (`objdump`). It was built on the server only and its source is not committed. TPC-H, scale factor 10,
16 threads, 6 rounds of 3 repetitions, rounds rotated, under the build lock (`raw/bound.sh`). Times are medians over the rounds, changes are against `packed4`.

| | `packed4` (ms) | control (copy) | `bound` (plain operations) |
|---|---:|---:|---:|
| query 18 | 65.0 | +0.0 % | -3.1 % |
| query 13 | 91.5 | -1.6 % | -4.9 % |
| query 15 | 19.0 | +0.0 % | +2.6 % |
| TPC-H ratio, median of the rounds | 1 | 0.9941 (0.968 to 1.035) | 1.0116 (0.935 to 1.076) |

Query 18 in the six rounds (ms): `packed4` 63 to 68, control 62 to 67, `bound` 59 to 66. The ranges overlap, so even the 3.1 % is within the noise of this
measurement.

## Verdict

The measured median gain of query 18, 3.1 %, is below the 5 % at which the method continues, so the experiment stops here by its rule. Rules (b) to (e) were
not evaluated and no correct variant was measured.

This is a decision by a fixed rule, not a proof: the ranges overlap, so six rounds do not exclude that the true gain is above 5 %. They do speak against the
expected 10 to 22 %, and TPC-H as a whole shows no gain (1.0116, control 0.9941).

## Against the expectations

Expected were 10 to 22 % for query 18 and measured are 3 %. E098 took the share of the samples of `Sink` (34 % of the query) and the 65 % of them that follow
a locked instruction as the cost of the locked instructions. Without them the query is hardly faster, so most of that time is something else, probably waiting
for the memory that these instructions read, which a sample places on the instruction behind them. No hardware counter was read, so this is an interpretation.
All times are wall times with 16 threads; with one thread the bound was not measured.

A lesson for the next bounds: samples behind a locked instruction are not a bound for it; only a binary without the instruction is.
