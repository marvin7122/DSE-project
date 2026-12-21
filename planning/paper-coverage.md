# What the paper describes and what exists here

Source: Birler et al., DaMoN 2024 ([doi:10.1145/3662010.3663442](https://doi.org/10.1145/3662010.3663442)). The order of the open rows is the proposed work order.

| Part of the paper | Section, figure | State |
|-------------------|-----------------|-------|
| Directory plus adjacency array, sentinel entry | 3.1, 3.3.3, Fig. 2 and 4 | done |
| Addresses in the directory | 3.1, Fig. 4 | done, experiment 002 |
| Bloom filter tags with lookup table | 3.2, Fig. 6 and 7 | done |
| `hash64` | 3.2, Fig. 8 | done; the paper does not state its seeds |
| Count, prefix sum, copy | 3.3.2, 3.3.3, Fig. 10 | done |
| Figures 3, 5 and 7 | 4 | benchmarks exist, no plots yet |
| Hash partitioning of the build side | 3.3.1, Fig. 9 | done, experiment 005 |
| Three-level bump allocator | 3.3.1, Fig. 9 | done, experiments 005 and 006 |
| Parallel build over partitions | 3.3, Fig. 10 | done, experiment 005 |
| Chained table with atomic build, the competitor | 3.4, Fig. 11 | done, experiment 007 |
| Build throughput by thread count | 4, Fig. 12 | done; the shape of the paper appears with 7'207'200 tuples, see experiment 011 |
| Memory allocation: write before read, huge pages | 3.3.1, 3.5 | done for one thread, experiments 003 and 004 |
| Open addressing (Robin Hood) as a second competitor | 4, Fig. 16 | done for the microbenchmarks, experiment 013; the paper does not describe its variant |
| Software write-combine buffers | abstract, 3.3.1 | done: the paper gets their effect from the small chunks, not from separate buffers |
| `hash32` for 32-bit keys | 3.2, Fig. 8 | done as a function, experiment 014; the tables use 64-bit keys |
| Linking instead of copying large tuples | 3.4, Fig. 11 | done, experiment 015; the caller chooses the table, nothing switches by itself |
| Umbra, TPC-H, TPC-DS, JOB, LDBC, CE | 4, Fig. 13 to 16 | out of scope: needs a full database system |
