# Catalogue of performance techniques

Purpose: find techniques systematically, test each once, and never test the same one twice. `PROTOCOL.md` says how one experiment runs, this
file says which one comes next, and `LOG.md` holds the results.

## How the catalogue is used

1. **Collect.** Sort every idea into one family below, with its source (paper, other system, profile). A family with few tests shows a gap.
2. **Bound.** Before writing code, compute the largest possible gain: the share of the time that the technique can remove, from a profile. If a
   part takes 5 % of the time, no technique for this part gains more than 5 %. Drop ideas whose bound is below the noise.
3. **Rank.** Order by bound times chance of success, divided by effort. Cheap tests (a compiler flag, a constant) come first.
4. **Try.** One technique per experiment, expectation written first, a throwaway version if that is cheaper. Measure single joins, the ten join
   shapes and TPC-H, because a gain on one shape can be a loss on another.
5. **Decide.** Keep, reject, or keep behind a rule that chooses by the data. Record rejected ideas with the reason.
6. **Combine and repeat.** After three to five kept changes, measure all of them together, profile again and compute the bounds again, since
   the slowest part has moved.

## Families

State: tested (experiment number), open, or gap (no test in this family yet).

| Family | Technique | State |
|---|---|---|
| Fewer cache misses | Huge pages for the tables; hot and cold data apart; small chunks | kept: E004, E041, E022 |
| | Prefetching in blocks | kept: E026, E039, E050 |
| | Tuples in the bucket; no stored keys for dense ranges | kept: E072, E067, E074 |
| | Order the probe side by partition | kept, chosen by rule: E036, E056, E057 |
| | Interleaved probes that refill finished places (AMAC) instead of fixed blocks | open |
| Smaller data | 32-bit keys; build columns in the tuple | kept: E043, E064, E070 |
| | Key as 32-bit distance from the smallest key; values with fewer bytes (frame of reference) | open |
| SIMD | Compare all keys of a bucket with one instruction | gap |
| | Hash, look up and compact the list of matches with AVX-512 | gap |
| Fewer branches | Comparison of the first two tuples; candidate lists without branches | kept: E045, E039 |
| Compiler | Newer instruction set (x86-64-v4) | rejected: E075 |
| | Profile-guided and link-time optimization | open, at most 3 % for TPC-H |
| Less work before the join | Bloom filter tags; range and Bloom filter for the scan | kept: E029, E061 |
| | Exact bitmap of the dense table as filter for the scan | open |
| Less work after the join | Read build columns only when a later operator needs them | open; E065 rejected a related idea |
| | Join and aggregation in one step | open |
| Better algorithm by data | Three tables chosen by the keys | kept: E067, E072, E073 |
| | Build on the other side if that is cheaper | open |
| Parallelism | Morsels for the probe; partitioned build; partition count by size | kept: E035, E005, E063 |
| | Threads and data of one L3 cache kept together; DuckDB's scheduler for the build | open |
| More queries profit | Several key columns | kept: E076 |
| | Semi joins; semi and anti joins that return the build side, with one extra condition `<>` | kept: E077, E078 |
| | Mark joins; anti joins that return the probe side; joins on expressions | open |
| | Use the new tables in `hash_join` of the library | open |

## Bounds from the profile of the 22 TPC-H queries (2026-12-25, state of E074, scale factor 10, 16 threads)

Raw data: `experiments/076-several-key-columns/raw/budget/`. The classes come from the names of the functions, so they are approximate.

| Part of the CPU time | Share | What it bounds |
|---|---|---|
| Scan and decompression | 21.5 % | nothing here; only fewer scanned rows help |
| Kernel | 13.6 % | page faults of all operators, not only of the join |
| DuckDB's row format and hashing | 11.3 % | in part joins that DuckDB keeps, in part aggregations |
| Aggregation | 10.0 % | join and aggregation in one step |
| DuckDB's joins | 6.2 % | more replaced joins: queries 9, 21, 22, 20, 4 |
| Filters that joins send to the scans | 5.5 % | exact bitmap as filter |
| Our joins | 3.0 % | SIMD, smaller data, compiler flags for our code |
| Other | 28.9 % | strings, comparisons, copies |

Order that follows for TPC-H: more replaced joins first (two key columns, then semi and anti joins), then the filters. SIMD and smaller tuples can
only show in the single joins and the join shapes.
