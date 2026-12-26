# Catalogue of performance techniques

Purpose: find techniques systematically, test each once, and never test the same one twice. `PROTOCOL.md` says how one experiment runs, this
file says which one comes next, and `LOG.md` holds the results.

## How the catalogue is used

1. **Collect.** Sort every idea into one family, with its source (paper, other system, profile). A family with few tests shows a gap.
2. **Bound.** Before writing code, compute the largest possible gain: the share of the time that the technique can remove, from a profile. If a
   part takes 5 % of the time, no technique for this part gains more than 5 %. Drop ideas whose bound is below the noise.
3. **Rank.** Order by bound times chance of success, divided by effort. Cheap tests (a compiler flag, a constant) come first.
4. **Try.** One technique per experiment, expectation written first, a throwaway version if that is cheaper. Measure single joins, the ten join
   shapes and TPC-H, because a gain on one shape can be a loss on another.
5. **Decide.** Keep, reject, or keep behind a rule that chooses by the data. Record rejected ideas with the reason.
6. **Combine and repeat.** After three to five kept changes, measure all of them together, profile again and compute the bounds again, since
   the slowest part has moved.

## Tested techniques

The effects belong to the setup of their experiment and cannot be added up. "KPI" means the table alone, "SF 10" a query in DuckDB at scale factor 10.

| Family | Technique | Source | Result |
|---|---|---|---|
| Fewer cache misses | Huge pages for the tables | - | kept, E004: one match per probe -29 %, fresh build -33 % (KPI) |
| | Small chunks for the collected tuples | paper | kept, E022: fresh build -8 % (KPI) |
| | Hot metadata of the collector apart from cold data | - | kept, E041: large builds with one thread -7 % (KPI) |
| | Prefetching during the partitioned build | - | kept, E026: build into reused memory -6 % (KPI) |
| | Prefetching in blocks of probes | Chen et al. 2004 | kept, E039, E050: join -7 to -27 % if at least half of the probes match |
| | Order the probe side by partition | Balkesen et al. 2013 | kept by rule, E036, E056, E057: about half the time for two large joins, slower for small ones |
| | Tuples inside the bucket | Ross 2007 | kept, E072: sparse unique keys -37 % (one column) |
| | No stored keys for dense ranges | Barber et al. 2014 | kept, E067, E074: single joins -43 to -70 % (SF 10) |
| Smaller data | Keys of 32 bits | - | kept, E043: one match per probe -21 % for the small table (KPI) |
| | Build column in the tuple instead of a row address | - | kept, E064: lineitem with part -30 % (SF 10) |
| Fewer branches | First two tuples compared without a branch | - | kept, E045: one match per probe -17 % (KPI) |
| SIMD | Compare all keys of a bucket at once (AVX2) | Ross 2007 | kept, E079: sparse unique keys -24 % with one thread, -7 % with 16 |
| SIMD | Pack several key columns with loops that the compiler can vectorize | profile | kept, E080: query 9 -8 % with one thread, -4 % with 16 |
| Compiler | Newer instruction set (x86-64-v4) | - | rejected, E075: no effect. GCC does not use SIMD for the comparison in a bucket (E079) |
| Less work before the join | Filter tags in the directory, tested with fewer instructions | paper | kept, E029: no match -23 % (KPI) |
| | Range, bitmap and Bloom filter for the scan of the probe side | DuckDB | kept, E061: most of the first deficit in TPC-H |
| | Exact bitmap of the dense table as filter for the scan | - | rejected without measurement: DuckDB's bitmap has one bit per possible key up to a range of 2^26, so it is exact for all TPC-H keys at SF 10 (`PrefixRangeFilter::Initialize`, `shift` is 0) |
| | Reuse the memory of the tables between joins | profile | rejected without measurement: our code causes 5 % of the page faults, reading the database file 61 % |
| Less work after the join | Output chunks that refer to the list of matches | - | rejected, E065: 1 to 2 % slower |
| Better algorithm by data | Three tables chosen by the keys | - | kept, E067, E072, E073 |
| Parallelism | Partitioned build | paper | kept, E005 |
| | Small work packages for the probe | Leis et al. 2014 | kept, E035: 6 to 12 times faster with 16 workers |
| | Number of partitions by the size of the build side | - | kept, E063: TPC-H from -1.6 to -4.7 % against DuckDB |
| More queries profit | Several key columns | - | kept, E076: query 9 -11 % |
| | Semi joins | - | kept, E077: single semi join -40 % against DuckDB |
| | Semi and anti joins that return the build side | - | kept, E078: query 4 -33 %, query 21 -15 % |
| Beyond the join | Aggregation on dense keys in arrays, shared by all threads | Barber et al. 2014 | kept as an option, E081: query 18 -60 %, TPC-H -13.1 % |

## Open techniques, in the order of the next tests

Bound: the largest possible gain, from the profile below or from an experiment. Chance and effort are estimates: high, medium, low.

| Rank | Technique | Family | Source | Bound | Chance | Effort |
|---|---|---|---|---|---|---|
| 1 | E083: mark neighbouring keys of the dense table with one atomic operation | parallelism | profile | 6.8 % of query 9, 0.7 % of TPC-H | high | written, in the queue |
| 2 | Build of the dense table: place the values with fewer cache misses | fewer cache misses | profile | 0.9 % of TPC-H | medium | medium |
| 3 | E082: profile-guided optimization of the extension | compiler | GCC manual | part of 8.5 % of TPC-H (our joins) | low | in the queue |
| 5 | Hash, look up and compact the matches with AVX-512 | SIMD | Polychroniou et al. 2015 | part of 8.5 % of TPC-H; more for small tables | medium | high |
| 6 | Join and aggregation in one step | less work after the join | Moerkotte and Neumann 2011 | what is left of the aggregation after E081; needs a new profile | low | high |
| 7 | Read build columns only when a later operator needs them | less work after the join | Abadi et al. 2007 | part of 9.9 % (rows and hashing, mostly aggregation) | medium | high |
| 8 | Mark joins and anti joins that return the probe side | more queries | - | 1.2 % of TPC-H (all joins that DuckDB still computes) | high | medium |
| 9 | Keys as 32-bit distance from the smallest key | smaller data | - | joins with sparse keys in a range below 2^32 only | medium | medium |
| 10 | Interleaved probes that refill finished places | fewer cache misses | Kocberber et al. 2015 | small: most chains have one bucket | low | medium |
| 11 | Threads and data of one L3 cache kept together | parallelism | - | unknown | low | high |
| 12 | Build on the other side if that is cheaper | better algorithm | - | unknown; DuckDB chooses the side | low | medium |
| 13 | Use the new tables in `hash_join` of the library | more programs profit | E067, E072 | none for DuckDB | high | medium |

The sources Barber et al. and Ross are checked and cited in the report. The other names are pointers from memory; check them before citing.

## Bounds from the profile of the 22 TPC-H queries (2026-12-26, state of E078, scale factor 10, 16 threads)

Raw data: `experiments/078-right-semi-anti-join/raw/profile/` and `raw/page-faults/`. The classes come from the names of the functions, so they are
approximate. The column "E074" is the profile before E076 to E078 (`experiments/076-several-key-columns/raw/budget/`).

| Part of the CPU time | E074 | E078 | What it bounds |
|---|---|---|---|
| Scan and decompression | 21.5 % | 22.3 % | nothing here; only fewer scanned rows help |
| Kernel | 13.6 % | 13.3 % | page faults, of which reading the file causes 61 % and our code 5 % |
| Aggregation | 10.0 % | 10.1 % | join and aggregation in one step |
| DuckDB's row format and hashing | 11.3 % | 9.9 % | mostly aggregation; the rest is output columns in rows |
| Our joins | 3.0 % | 8.5 % | SIMD, smaller data, compiler flags for our code |
| Filters that joins send to the scans | 5.5 % | 5.9 % | nothing known: the filters are exact already |
| DuckDB's joins | 6.2 % | 1.2 % | more replaced joins: queries 16, 20, 22 |
| Other | 28.9 % | 28.8 % | strings, comparisons, copies |

Half of our 8.5 % belongs to query 9 (4.4 %), another fifth to query 21 (1.8 %).
