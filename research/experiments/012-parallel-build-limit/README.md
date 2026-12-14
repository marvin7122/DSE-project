# E012: what limits the parallel build beyond 8 threads

Question: from 8 threads on, the unchained build gains nothing (E007, E011). Is the limit the memory bandwidth, or the
second L3 cache, whose cores have to fetch data from the first one?

Method: `placed_build_bench` repeats the parallel build (256 partitions for 720'720 tuples, 1'024 for 7'207'200) on a
chosen set of CPUs. CPUs 0 to 7 share one L3 cache, CPUs 8 to 15 the other. `perf stat -a` counts the read and write
commands of both memory controllers (64 bytes each). The reference for the bandwidth is the mode `copy`, in which the
same CPUs copy arrays that are far larger than the caches.

Expectations, written before the measurement:

1. If the second L3 cache is the limit, 8 threads on 4 + 4 cores are clearly slower than 8 threads on one L3 cache.
2. If the memory bandwidth is the limit, the build with 8 threads moves at least 80 % of the bytes per second that the
   copy with 16 threads moves, and 4 + 4 cores are as fast as 8 + 0.

My expectation: bandwidth for 7'207'200 tuples, the second L3 cache for 720'720 tuples.

## Result

Method change after the first run: `placement.csv` (`run.sh`) counts the traffic of the whole process, and generating
the tuples takes a large part of a `copy` run. Its traffic columns are therefore no reference; its times are valid.
`traffic.csv` (`run_traffic.sh`) subtracts a run with R repetitions from one with 3 R, which removes the setup. The copy
confirms the counters: 64 bytes read and 32 bytes written per tuple of 32 bytes, because the processor reads a cache
line before it writes to it.

Medians of three rounds; traffic is the sum of reads and writes:

| Variant       | 720'720: ns per tuple | GB/s | 7'207'200: ns per tuple | GB/s | Copy: GB/s |
|---------------|------|------|------|------|------|
| 1 thread      | 8.45 | 14.1 | 11.24 | 20.1 | 51.4 |
| 4 threads     | 3.19 | 38.8 | 5.01 | 45.7 | 55.6 |
| 8 on one L3   | 2.50 | 46.8 | 4.23 | 54.2 | 54.4 |
| 8 as 4 + 4    | 2.87 | 49.4 | 4.17 | 54.5 | 55.0 |
| 16 threads    | 3.01 | 50.3 | 4.26 | 53.8 | 53.9 |

- 7'207'200 tuples: the memory bandwidth is the limit. With 8 threads the build moves as many bytes per second as the
  copy, and the placement changes the time by less than 2 %.
- 720'720 tuples: the second L3 cache costs time. 8 threads on 4 + 4 cores take 15 % longer than on one L3 cache,
  because they read 100 instead of 78 bytes per tuple from memory. The build also runs at 86 to 93 % of the bandwidth of the
  copy, so the memory is close to its limit as well.

Consequence: more threads cannot speed up the build on this machine; fewer bytes per tuple can. The large build reads
156 and writes 74 bytes per tuple of 32 bytes. It writes every tuple twice, and each write first reads the cache line,
which adds about 64 bytes. Writing around the cache (non-temporal stores) would avoid these reads: backlog item E017.
