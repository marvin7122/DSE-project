# E046: build small tables without partitions

Status: rejected (2026-12-22). Baseline: E045. The sections up to "Expectations" were written before the measurement.

## Observation

With 720'720 tuples and one thread, the chained build takes 4.75 ms and the unchained build 7.26 ms (`make micro`). The
unchained build runs 0.82 instructions per cycle with almost no branch misses, so it waits for memory. It writes every
tuple twice, once into a partition chunk and once into the table. E009 introduced the partitions, because random writes
into the whole table were slower. That build had no prefetching across the whole table.

## Change

If the tuples take at most 32 MiB (the L3 cache of one core complex), the build skips the partitions. It counts and
copies the tuples in blocks of 32: compute the hashes, prefetch the directory entries, then the targets, then copy.

## Expectations

1. `build_fresh_ns` and `build_reused_ns` fall by 10 to 25 %.
2. The parallel builds and all probes stay the same, because their code does not change.
3. A variant that loads the whole tuple array into the cache before the copy pass is faster for `build_reused_ns`, because
   sequential loads from memory are cheaper than random ones.

## Result (server, 9 rounds)

| KPI | Baseline | No partitions (`ab.csv`) | Target loaded first (`load-target-first/ab.csv`) |
|---|---|---|---|
| build_fresh | 9.13 ns | 12.98 ns (+42 %) | 13.41 ns (+46 %) |
| build_reused | 7.26 ns | 11.78 ns (+62 %) | 12.07 ns (+66 %) |

Expectations 1 and 3 are refuted, 2 holds. Even with block prefetching, two passes of random accesses to the whole table
cost more than writing every tuple twice. This confirms E009 and the partitioned build of the paper for a table that
fits into the L3 cache. `candidate.diff` holds the code, `lines.txt` and `symbols.txt` the profile that led to the idea.
