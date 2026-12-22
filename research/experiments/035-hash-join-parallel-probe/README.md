# E035: probe the hash join with several threads

Status: kept, new feature (2026-12-22). Baseline: E051 with one thread. The sections up to "Expectations" were written before
the measurement.

## Question

The build uses up to 32 threads, but the join probes with one. How far does the probe scale on 16 cores with 32 hardware
threads and two L3 caches of 32 MiB?

## Change

`parallel_hash_join` splits the probe side into morsels of 16'384 tuples. Every worker of a `WorkerTeam` takes the next
morsel when it is done with one, and joins it with the code of `hash_join`. Every worker writes its own output, so the
workers share only the counter of the next morsel. The result has one part per worker, and its order is unspecified.
Source: Leis et al., "Morsel-Driven Parallelism", SIGMOD 2014.

## Method

`parallel_join_bench` with 1, 2, 4, 8, 16 and 32 workers, 16'777'216 probe tuples, hit rates 0, 0.5 and 1, one match per
key, and 720'720 or 7'207'200 build tuples. Three runs, medians. No thread is pinned to a core.

## Expectations

1. With 720'720 build tuples, the unchained join is at least 6 times faster with 8 workers and at least 10 times with 16.
2. With 7'207'200 build tuples, the speedup with 16 workers is below 10, because the memory bandwidth is shared.
3. 32 workers are less than 1.4 times faster than 16, because two threads share the caches of a core.
4. The unchained table stays the fastest table with 720'720 tuples at every worker count.
5. `hash_join` with one thread keeps its speed within 3 %, although its loop moves into a function.

## Result (server, `raw/parallel_*.csv`, medians of 3 runs)

Unchained join, nanoseconds per probe and speedup over one worker:

| Build tuples | Hit rate | 1 | 2 | 4 | 8 | 16 | 32 workers |
|---|---|---|---|---|---|---|---|
| 720'720 | 0 | 1.77 | 0.94 (1.9) | 0.50 (3.5) | 0.32 (5.5) | 0.29 (6.1) | 0.29 (6.1) |
| 720'720 | 0.5 | 9.17 | 4.72 (1.9) | 2.57 (3.6) | 1.46 (6.3) | 0.79 (11.6) | 0.71 (13.0) |
| 720'720 | 1 | 15.07 | 8.62 (1.7) | 4.87 (3.1) | 2.96 (5.1) | 1.90 (7.9) | 1.82 (8.3) |
| 7'207'200 | 0 | 9.34 | 4.90 (1.9) | 2.62 (3.6) | 1.45 (6.4) | 1.00 (9.4) | 0.94 (9.9) |
| 7'207'200 | 0.5 | 19.91 | 10.50 (1.9) | 5.86 (3.4) | 3.65 (5.5) | 2.57 (7.8) | 2.53 (7.9) |
| 7'207'200 | 1 | 29.20 | 16.05 (1.8) | 9.18 (3.2) | 5.75 (5.1) | 4.84 (6.0) | 4.59 (6.4) |

Time with 16 workers, chained / unchained / Robin Hood:

| Build tuples | Hit rate 0 | Hit rate 0.5 | Hit rate 1 |
|---|---|---|---|
| 720'720 | 0.31 / 0.29 / 1.56 | 1.13 / 0.79 / 2.42 | 2.74 / 1.90 / 3.29 |
| 7'207'200 | 1.11 / 1.00 / 2.88 | 3.67 / 2.57 / 4.15 | 5.91 / 4.84 / 4.99 |

1. Refuted for most cases: the speedup is 5.1 to 6.3 with 8 workers and 6.1 to 11.6 with 16. Only hit rate 0.5 reaches the
   expected values. With hit rate 0, 16 workers need 0.29 ns per probe, which is 55 GB/s of probe tuples; the memory
   bandwidth probably limits this case, but no counter was read.
2. Holds: the speedup with 16 workers is 6.0 to 9.4.
3. Holds: 32 workers are at most 1.34 times faster than 16 for all tables, and at most 1.11 times for the unchained table.
4. Holds. With 7'207'200 tuples and hit rate 1, Robin Hood is faster up to 4 workers and the unchained table from 8 on.
5. Holds except for two cases that change by 3.1 %, one in each direction (`raw/e051w1_*.csv`, `raw/e035_*.csv`).

ThreadSanitizer reports no race in any test. On this server it needs `setarch -R ctest --preset tsan`, because its runtime
stops with "unexpected memory mapping" if the kernel randomizes the addresses.
