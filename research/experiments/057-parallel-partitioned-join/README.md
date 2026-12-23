# E057: order the probe side by hash partition with several threads

Status: kept as a separate function, together with E058 (2026-12-23). Baseline: E056. The sections up to "Expectations" were
written before any measurement.

## Question

With one thread, ordering the probe side by hash partition halves the time of two TPC-H joins at scale factor 10 (E036).
`parallel_hash_join` does not partition. Does the gain remain with several threads, which share the memory bandwidth?

## Change

`parallel_partitioned_hash_join` partitions in three steps: every worker counts the tuples of its part of the probe side per
partition, a prefix sum over partitions and workers gives every worker its own places, and every worker copies its tuples there.
`parallel_hash_join` then joins the result. No step needs synchronization between single tuples.
Source: Balkesen et al., "Main-Memory Hash Joins on Multi-Core CPUs: Tuning to the Underlying Hardware", ICDE 2013.

## Method

`parallel_trace_join_bench` replays the four TPC-H key traces at scale factors 1 and 10 with 1, 4, 8, 16 and 32 workers and 1'024
partitions, for all three tables. Median of 3 repetitions, 3 runs. No thread is pinned; huge pages are on (`run.sh`).

## Expectations

1. For customer-orders and part-lineitem at scale factor 10, the unchained join with partitioning is at least 25 % faster with 8
   workers and at least 15 % faster with 16. The gain is smaller than with one thread, because the copy needs bandwidth.
2. For the other two joins at scale factor 10, it is slower with 16 workers.
3. At scale factor 1, it is slower for all four joins with 16 workers.
4. With one worker, the times differ from `partitioned_hash_join` in E036 by at most 5 %.

## Result (`raw/`, medians of 3 runs)

Unchained table, nanoseconds per probe tuple, plain and partitioned:

| Scale factor | Build side, probe side | 1 worker | 4 | 8 | 16 | 32 |
|---|---|---|---|---|---|---|
| 1 | customer, orders | 8.15, 10.82 | 3.67, 4.29 | 1.89, 3.51 | 0.96, 3.80 | 1.26, 6.17 |
| 1 | part, lineitem | 9.42, 11.59 | 3.51, 4.88 | 2.41, 3.82 | 1.89, 3.83 | 1.54, 4.26 |
| 1 | filtered orders, lineitem | 5.30, 8.42 | 1.79, 3.19 | 0.89, 2.69 | 0.77, 2.82 | 0.83, 3.48 |
| 1 | orders, lineitem | 11.86, 11.47 | 4.23, 4.78 | 3.01, 3.83 | 2.27, 4.21 | 2.26, 4.73 |
| 10 | customer, orders | 21.57, 11.67 | 6.98, 5.15 | 4.14, 3.71 | 3.05, 3.55 | 2.95, 4.20 |
| 10 | part, lineitem | 22.97, 10.34 | 7.38, 4.81 | 5.07, 4.00 | 4.25, 4.02 | 3.85, 4.02 |
| 10 | filtered orders, lineitem | 7.93, 8.87 | 2.42, 3.39 | 1.56, 2.78 | 1.36, 2.77 | 1.27, 2.92 |
| 10 | orders, lineitem | 12.69, 11.86 | 4.33, 5.08 | 3.21, 4.25 | 2.88, 4.28 | 2.82, 4.38 |

1. Refuted: the gain is 10 % (customer) and 21 % (part) with 8 workers instead of at least 25 %. With 16 workers, part gains
   5 % and customer loses 16 %.
2. Holds: the other two joins at scale factor 10 are 48 and 103 % slower with 16 workers.
3. Holds: at scale factor 1, all four joins are slower with 16 workers, by 86 to 294 %.
4. Refuted for one join: with one worker, 7 of the 8 partitioned joins are within 5 % of E036 and E056, but customer-orders at
   scale factor 1 takes 10.8 instead of 9.5 ns.

The chained and the Robin Hood table behave alike; with 16 workers, they still gain 23 and 17 % on part-lineitem.

## Where the time goes (`phase_times.cpp`, scale factor 10, nanoseconds per probe tuple)

| Build side, workers | Write to fresh memory | Partition | Join the ordered probe side | Plain join |
|---|---|---|---|---|
| customer, 1 | 0.79 | 2.87 | 8.66 | 21.48 |
| customer, 8 | 0.65 | 1.98 | 2.17 | 3.81 |
| customer, 16 | 0.73 | 2.07 | 1.73 | 2.85 |
| part, 1 | 0.82 | 2.89 | 7.28 | 23.02 |
| part, 8 | 0.68 | 1.93 | 2.25 | 5.13 |
| part, 16 | 0.70 | 1.90 | 2.15 | 4.34 |

The joins of the ordered probe side are faster than the plain joins with every number of workers. The partitioning takes about
2 ns per tuple from 4 workers on and does not get faster with more. This fits a limit by the memory bandwidth, but no counter
was measured to prove it. E058 tries to reduce the memory traffic of the partitioning.
