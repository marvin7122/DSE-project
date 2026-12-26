# E083: mark neighbouring keys of the dense table with one atomic operation

Status: rejected (2026-12-26), no effect. The expectation was written before the measurement.

## Question

In the profile of query 9 after E080, `mark_present_keys` takes 6.8 % of the CPU time. The table is mostly the one of the 15 million orders. The function sets
one bit per build tuple with an atomic operation, which takes about 20 cycles even without contention. The orders come sorted, with 8 of 32 possible keys
present, so about 8 tuples in a row change the same word. Is it faster to collect their bits first?

## Change

Each worker collects the bits of consecutive tuples that belong to the same word and writes them with one atomic operation.

## Hypothesis (scale factor 10)

- Query 9 with 16 threads: 2 to 4 % less time; with one thread 0 to 1 %, because a single worker uses no atomic operation.
- Joins with orders as build side alone, 16 threads: 1 to 3 % less time.
- Build keys in random order: up to 1 % more time, because every tuple also compares its word with the last one.

## Result

Scale factor 10, 4 rounds of 5 repetitions, mean time in ms (median in brackets). "Before" is E081 with its aggregation switched off.

| Query | Threads | before | after |
|---|---|---|---|
| TPC-H query 9 | 16 | 98.7 (99.5) | 98.9 (97.0) |
| orders and lineitem | 16 | 54.8 (54.0) | 54.5 (54.0) |
| customer and orders | 16 | 9.7 (9.0) | 10.2 (10.0) |
| part and lineitem | 16 | 23.8 (23.5) | 23.0 (23.0) |
| TPC-H query 9 | 1 | 862.0 (863.0) | 860.6 (859.0) |

- No query changes by more than the difference between the rounds, and the ten join shapes with 16 threads change by -2 to +2 %.
- So the atomic operations are not what the time of `mark_present_keys` goes into. The function is also the first one to read all tuples after they were
  written, so waiting for main memory is the likely cause. This was not measured.
- The change is rejected, because the code would be longer without a gain. It is kept as `change.patch`.
- Tests: 286 comparisons without a difference, `make daily` 145 of 145.

Raw data: `raw/`.
