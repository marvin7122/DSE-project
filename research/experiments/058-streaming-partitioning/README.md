# E058: write full cache lines when partitioning the probe side

Status: kept for several workers (2026-12-23). Baseline: E057. The sections up to "Expectations" were written before any
measurement.

## Problem

In E057, the join over the ordered probe side scales with the threads, but the partitioning does not: it takes 2.9 ns per tuple
with one worker, 1.9 to 2.0 ns with 8 and no less with 16. Every worker writes to 1'024 places in turn. The processor reads each
cache line of the target from memory before the first write to it, although all of it is overwritten.

## Change

Every worker collects the tuples of a partition in a buffer of one cache line (4 tuples) and writes a full buffer with streaming
stores, which do not read the target first. The 1'024 buffers take 64 KiB and fit into the L2 cache.
Source: Balkesen et al., "Main-Memory Hash Joins on Multi-Core CPUs", ICDE 2013 (software write-combining buffers).

## Method

`parallel_trace_join_bench` of E057, both programs in turn, on the TPC-H keys at scale factors 1 and 10. Median of 3 runs.

## Expectations

The target needs 32 instead of 48 bytes of traffic per tuple, not counting the pages that the kernel clears.

1. The partitioned unchained joins at scale factor 10 with 8 and 16 workers get at least 0.3 ns per tuple faster, all four of them.
2. With 16 workers, part-lineitem is then at least 10 % faster partitioned than plain. The other three remain slower.
3. With one worker, the partitioned joins get at least 3 % faster at scale factor 10.
4. The plain joins change by less than 5 %.

## Result (`raw/`, medians of 3 runs)

Unchained table, scale factor 10, nanoseconds per probe tuple: partitioned join before and after, and the new partitioned join
against the plain join:

| Build side, probe side | 1 worker | 4 | 8 | 16 | 32 |
|---|---|---|---|---|---|
| customer, orders | 11.66, 14.20 (-34 %) | 5.18, 5.11 (-27 %) | 3.75, 3.56 (-12 %) | 3.25, 3.47 (+12 %) | 4.26, 3.91 (+30 %) |
| part, lineitem | 10.34, 12.71 (-45 %) | 4.83, 4.66 (-37 %) | 4.12, 3.69 (-27 %) | 3.98, 3.75 (-14 %) | 4.04, 3.53 (-13 %) |
| filtered orders, lineitem | 8.89, 9.22 (+16 %) | 3.40, 3.13 (+29 %) | 2.78, 2.48 (+58 %) | 2.79, 2.47 (+82 %) | 2.92, 2.59 (+104 %) |
| orders, lineitem | 11.88, 12.22 (-4 %) | 5.08, 4.83 (+7 %) | 4.35, 4.03 (+28 %) | 4.34, 4.05 (+40 %) | 4.43, 4.15 (+41 %) |

1. Refuted: orders-lineitem and filtered orders-lineitem gain about 0.3 ns with 8 and 16 workers, part-lineitem 0.43 and 0.23 ns,
   but customer-orders only 0.19 ns with 8 workers, and it is 0.22 ns slower with 16.
2. Holds: with 16 workers, part-lineitem is 14 % faster partitioned than plain; the other three are 12 to 82 % slower.
3. Refuted: with one worker, the partitioned joins get 3 to 23 % slower. The cost is about 2.4 ns per tuple for scattered keys
   and 0.3 ns for line items, which follow each other by order. A likely reason is the test whether a line is full, which the
   processor cannot predict for scattered keys; no counter was measured.
4. Holds at scale factor 10 (at most 4.6 %). At scale factor 1, the plain joins, which did not change, vary by up to 27 %
   with 16 workers. Differences of the short joins at scale factor 1 are therefore not conclusive.

## Decision (written before its measurement)

One worker uses the simple loop of E036 again, and several workers use the line buffers. Expectation:

5. At scale factor 10, the partitioned unchained join with one worker is within 3 % of E057, and with 4, 8 and 16 workers within
   7 % of the first result above.

## Final result (`raw-final/`, medians of 3 runs)

Unchained table, scale factor 10, nanoseconds per probe tuple, plain and partitioned:

| Build side, probe side | 1 worker | 4 | 8 | 16 | 32 |
|---|---|---|---|---|---|
| customer, orders | 21.58, 11.70 (-46 %) | 7.00, 5.08 (-27 %) | 4.17, 3.57 (-14 %) | 2.84, 3.56 (+25 %) | 2.85, 3.96 (+39 %) |
| part, lineitem | 22.96, 10.34 (-55 %) | 7.37, 4.64 (-37 %) | 5.04, 3.70 (-27 %) | 4.34, 3.73 (-14 %) | 3.98, 3.88 (-3 %) |
| filtered orders, lineitem | 7.93, 8.61 (+8 %) | 2.42, 3.14 (+30 %) | 1.59, 2.50 (+57 %) | 1.35, 2.47 (+83 %) | 1.27, 2.60 (+105 %) |
| orders, lineitem | 12.66, 11.58 (-9 %) | 4.52, 4.82 (+7 %) | 3.18, 3.95 (+24 %) | 2.89, 4.00 (+38 %) | 2.91, 4.22 (+45 %) |

5. Holds: with one worker, the times are within 3 % of E057; with 4, 8 and 16 workers, within 3 % of the first result.

`parallel_partitioned_hash_join` stays a separate function. It pays off for large tables with scattered, matching probe keys and
up to 8 workers. With 16 workers, only part-lineitem still gains. `unordered_hash_join` (E056) remains a join for one thread,
because its limits do not depend on the number of workers.

`make daily` passes with 120 tests, and ThreadSanitizer reports no data race.
