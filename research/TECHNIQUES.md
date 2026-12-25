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
| Compiler | Newer instruction set (x86-64-v4), profile-guided and link-time optimization | gap |
| Less work before the join | Bloom filter tags; range and Bloom filter for the scan | kept: E029, E061 |
| | Exact bitmap of the dense table as filter for the scan | open |
| Less work after the join | Read build columns only when a later operator needs them | open; E065 rejected a related idea |
| | Join and aggregation in one step | open |
| Better algorithm by data | Three tables chosen by the keys | kept: E067, E072, E073 |
| | Build on the other side if that is cheaper | open |
| Parallelism | Morsels for the probe; partitioned build; partition count by size | kept: E035, E005, E063 |
| | Threads and data of one L3 cache kept together; DuckDB's scheduler for the build | open |
| More queries profit | Two key columns; semi and anti joins; joins on expressions; extra conditions | open |
| | Use the new tables in `hash_join` of the library | open |
