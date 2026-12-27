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
| | Prefetching of the stored build rows | profile | rejected, E085: no effect |
| | Text values in the build tuple instead of the row | - | rejected, E091: sparse keys with a text +26 % with one thread, +5 % with 16 (wider tuple) |
| | `always_inline` on the hot loops, aligned functions and loops | E091 | rejected by rule, E092: `sparse_duplicates` stable and 7 % faster, but one shape still moves by 14 % |
| | The same, judged with one process per shape | E092 | rejected for good, E093: one shape +7.2 % with one thread, a copy of the baseline +7.6 % on the same shape |
| | Collected build tuples in blocks on huge pages | E093 | kept, E094: lineitem with orders -22.5 % with one thread, +4.5 % with 16; TPC-H -1 to -2 % |
| | Two or three build values packed into one 64-bit word by column statistics | E096 | kept: `dense_orders_three_columns` -6 % with 1 thread, -33 % with 16, memory -32 %; only 4 TPC-H joins qualify |
| | Build values that do not fit into the payload word in the upper bits of the key word | E097 | not implemented: no join of the shapes or of TPC-H would get a smaller tuple |
| | Small blocks again where glibc keeps them (one thread only, or after 32 MiB per thread) | E095 | rejected: 16 threads -4 % and -1 % on lineitem with orders, peak memory of query 9 +16 % |
| | Order the probe side by partition | Balkesen et al. 2013 | kept by rule, E036, E056, E057: about half the time for two large joins, slower for small ones |
| | Tuples inside the bucket | Ross 2007 | kept, E072: sparse unique keys -37 % (one column) |
| | No stored keys for dense ranges | Barber et al. 2014 | kept, E067, E074: single joins -43 to -70 % (SF 10) |
| Smaller data | Keys of 32 bits | - | kept, E043: one match per probe -21 % for the small table (KPI) |
| | Build column in the tuple instead of a row address | - | kept, E064: lineitem with part -30 % (SF 10) |
| Fewer branches | First two tuples compared without a branch | - | kept, E045: one match per probe -17 % (KPI) |
| SIMD | Compare all keys of a bucket at once (AVX2) | Ross 2007 | kept, E079: sparse unique keys -24 % with one thread, -7 % with 16 |
| SIMD | Pack several key columns with loops that the compiler can vectorize | profile | kept, E080: query 9 -8 % with one thread, -4 % with 16 |
| Compiler | Newer instruction set (x86-64-v4) | - | rejected, E075: no effect. GCC does not use SIMD for the comparison in a bucket (E079) |
| | Clang 18 instead of GCC 14 | - | no switch, E087: six shapes -8 to -18 %, four +5 to +12 % with one thread; TPC-H the same |
| | Profile-guided optimization (`-fprofile-use`) | GCC manual | rejected, E082: trained joins -1 to -3 %, sparse unique keys up to +35 % |
| Less work before the join | Filter tags in the directory, tested with fewer instructions | paper | kept, E029: no match -23 % (KPI) |
| | Range, bitmap and Bloom filter for the scan of the probe side | DuckDB | kept, E061: most of the first deficit in TPC-H |
| | Exact bitmap of the dense table as filter for the scan | - | rejected without measurement: DuckDB's bitmap has one bit per possible key up to a range of 2^26, so it is exact for all TPC-H keys at SF 10 (`PrefixRangeFilter::Initialize`, `shift` is 0) |
| | Collect the bits of neighbouring keys before the atomic operation (dense table) | profile | rejected, E083: no effect |
| | Reuse the memory of the tables between joins | profile | rejected without measurement: our code causes 5 % of the page faults, reading the database file 61 % |
| Less work after the join | Output chunks that refer to the list of matches | - | rejected, E065: 1 to 2 % slower |
| Better algorithm by data | Three tables chosen by the keys | - | kept, E067, E072, E073 |
| Parallelism | Partitioned build | paper | kept, E005 |
| | Small work packages for the probe | Leis et al. 2014 | kept, E035: 6 to 12 times faster with 16 workers |
| | At most one own build thread per core | E086 | kept, E088: shapes with 32 threads -1 to -13 %, TPC-H -4 % |
| | One check of the capacity per match instead of `push_back` | E087 | kept, E089: sparse duplicates -14 % with one thread, -6 % with 16 |
| | One check of the capacity per chunk in the build | profile | kept, E090: lineitem with orders -3 to -5 % with one thread |
| | Two threads per core | - | measured, E086: DuckDB -10 %, extension -5 %; the lead falls from 27 to 23 % |
| | Number of partitions by the size of the build side | - | kept, E063: TPC-H from -1.6 to -4.7 % against DuckDB |
| More queries profit | Several key columns | - | kept, E076: query 9 -11 % |
| | Semi joins | - | kept, E077: single semi join -40 % against DuckDB |
| | Semi and anti joins that return the build side | - | kept, E078: query 4 -33 %, query 21 -15 % |
| Beyond the join | Aggregation on dense keys in arrays, shared by all threads | Barber et al. 2014 | kept as an option, E081: query 18 -60 %, TPC-H -13.1 % |
| | One loop per kind of column in this aggregation | profile | kept, E084: query 18 -9 % with one thread, -5 % with 16 |

## Open techniques, in the order of the next tests

Bound: the largest possible gain, from the profile below or from an experiment. Chance and effort are estimates: high, medium, low.

| Rank | Technique | Family | Source | Bound | Chance | Effort |
|---|---|---|---|---|---|---|
| 1 | Build of the dense table: place the values with fewer cache misses | fewer cache misses | profile | 0.9 % of TPC-H | medium | medium |
| 2 | Hash, look up and compact the matches with AVX-512 | SIMD | Polychroniou et al. 2015 | part of 14.8 % of TPC-H; more for small tables | medium | high |
| 3 | Join and aggregation in one step | less work after the join | Moerkotte and Neumann 2011 | 2.6 % of TPC-H (what is left of the aggregation), mostly without a join below | low | high |
| 4 | Read build columns only when a later operator needs them | less work after the join | Abadi et al. 2007 | part of 3.8 % (rows and hashing) | medium | high |
| 5 | Mark joins and anti joins that return the probe side | more queries | - | 1.0 % of TPC-H (all joins that DuckDB still computes) | high | medium |
| 6 | Keys as 32-bit distance from the smallest key | smaller data | - | joins with sparse keys in a range below 2^32 only | medium | medium |
| 7 | Interleaved probes that refill finished places | fewer cache misses | Kocberber et al. 2015 | small: most chains have one bucket | low | medium |
| 8 | Threads and data of one L3 cache kept together | parallelism | - | unknown | low | high |
| 9 | Build on the other side if that is cheaper | better algorithm | - | unknown; DuckDB chooses the side | low | medium |
| 10 | Use the new tables in `hash_join` of the library | more programs profit | E067, E072 | none for DuckDB | high | medium |

The sources Barber et al. and Ross are checked and cited in the report. The other names are pointers from memory; check them before citing.

## Pool of further ideas (collected 2026-12-26, by stage, not bounded yet)

The list is not complete and cannot be. New ideas come from three questions per stage: which resource limits it (cache, address translation, bandwidth,
instructions, branches, threads), can the work be avoided, and can the data decide at run time? An idea moves to the ranked list once a profile or a count gives its bound. "First" marks the ones to bound first. Ideas without a source come from our own
code and profiles.

| No. | Stage | Idea | Source | Note |
|---|---|---|---|---|
| 11 | Build | Write the dense table while the rows arrive, without collected tuples | - | first; saves two passes over the tuples; needs the key range from the statistics |
| 12 | Build | Partition the tuples while they are collected | paper | saves one copy for sparse keys |
| 13 | Build | Let the kernel provide all pages of a table in parallel before use (`MADV_POPULATE_WRITE`) | madvise(2) | our part of the page faults is 5 % |
| 14 | Build | Writes that bypass the cache while partitioning | Balkesen et al. 2013 | small chunks may already give the effect (E022) |
| 15 | Build | Use DuckDB's scheduler instead of own threads | - | saves starting threads; more important for many queries at once |
| 16 | Data size | Store build values as 32-bit distance from their smallest value | - | tried as E096 with a width per column |
| 17 | Data size | Keep short text or dictionary codes in the tuple | - | E091: a whole `string_t` doubles the tuple and is slower for sparse keys; open only for codes or texts that fit a 16-byte tuple |
| 18 | Data size | Keys and values of wide tuples in separate cache lines | - | helps if few probes match, costs a second miss otherwise |
| 19 | Data size | Pages of 1 GiB | - | needs a setting of the server |
| 20 | Probe | Prefetching in the dense table for keys in random order | Chen et al. 2004 | first; the probe has no prefetch today |
| 21 | Probe | No prefetching if the table fits into the L2 cache | - | saves instructions for small tables |
| 22 | Probe | One loop without compaction if every row has a match | - | common for foreign keys; can be tested per chunk |
| 23 | Probe | Look up equal neighbouring keys once | - | E053 and E055 tested this in the library, not in the extension |
| 24 | Probe | Fingerprints of 8 or 16 bits compared with SIMD | Boether et al. 2023 | the bucket table compares whole keys (E079) |
| 25 | Probe | Other fill level of the bucket table, or linear probing | Boether et al. 2023 | cheap: a constant |
| 26 | Probe | Merge both sides if both are sorted by the key | - | lineitem and orders are |
| 27 | Probe | Separate small table for very frequent keys | - | skewed probe sides only |
| 28 | Before the join | Send filters through several joins (predicate transfer) | Zhao et al. 2025, Qiao et al. 2026 | first; removes rows before all joins; large change of the plan |
| 29 | After the join | Keep many matches of one row as a list (factorized result) | arXiv 2412.16323 | only for joins with many matches |
| 30 | Parallelism | Place threads by L3 cache; replaces rank 8 | Fogli et al. 2024 | first; the server has two L3 caches; the paper reports up to 2 times against placement by NUMA node, on other processors |
| 33 | Compiler | Order of the machine code by a profile (BOLT) | - | small loops gain little |
| 34 | Aggregation | More functions and smaller ranges in the dense aggregation (`min`, `max`, `avg`) | E081 | not a join |
| 35 | Measurement | Time in microseconds and hardware counters per experiment | - | first; no gain by itself, but changes below 2 % become visible |
| 36 | Hash function | Cheaper hash (one multiplication, or key bits directly) for keys that are already spread | - | first; E037 tested only the number of CRC steps |
| 37 | Hash function | Hash all keys of a chunk in one SIMD loop before the lookup | - | the CRC instruction has no SIMD form, so this needs another hash |
| 38 | Hash function | Perfect hash function for small build sides that do not change | - | no collisions, slower build |
| 39 | Instructions | Unroll the probe loop and keep its state in registers | - | E052 did this in the library, not in the extension |
| 40 | Instructions | Compile a join for the exact columns of a query | - | large change; DuckDB does not generate code |
| 41 | Branches | Choose between a loop with and without branches by the measured share of matches | - | first; cheap, the share is known after the first chunk |
| 42 | Memory bandwidth | Compress collected tuples (distances to the last key) | - | with 16 threads, bandwidth limits more than waiting |
| 43 | Memory bandwidth | Aggregate or remove duplicates before the build side is stored | - | only build sides with many duplicates |
| 44 | Memory bandwidth | Return freed memory later, and not inside of the query | E093 | open; E094 made the faults for the collected tuples cheap without keeping memory, by huge pages |
| 45 | Address translation | Huge pages for DuckDB's row storage and buffers as well | - | first; the rows of E085 lie in ordinary pages |
| 46 | Address translation | Fewer partitions at once than the processor has TLB entries | - | E016 and E047 tested sizes without counting TLB misses |
| 47 | Avoided work | Leave the join out if it cannot change the result (foreign key, no build column used) | - | first; check whether DuckDB does this already |
| 48 | Avoided work | Stop the probe early for `LIMIT` and `EXISTS` | - | semi joins do this per key already |
| 49 | Avoided work | Reuse a table that two joins of a query build equally | - | TPC-H 21 reads lineitem three times |
| 50 | Avoided work | Skip whole blocks of the probe side by the exact set of build keys | - | DuckDB skips by smallest and largest value |
| 51 | Order of work | Order of several joins on one probe side by the measured share of matches | - | related to predicate transfer (28) |
| 52 | Order of work | Probe several tables in one loop instead of one operator per join | - | saves copying chunks between joins |
| 53 | Adaptive | Choose prefetch distance and block size while the query runs | - | E039 fixed them for one server |
| 54 | Adaptive | Switch the table when the statistics turn out wrong | - | robustness more than speed |
| 55 | Parallelism | Partition the probe side per thread in the extension | - | E036 and E057 did it in the library: half the time for two large joins |
| 56 | Parallelism | Overlap the build of independent joins | - | DuckDB builds them one after the other where the plan allows it |
| 57 | Parallelism | Counters and states of different threads never in one cache line | - | first; only a check of the code |
| 58 | Input and output | Larger or smaller chunks than 2048 rows between operators | - | DuckDB fixes the size when it is compiled |
| 59 | Robustness | Write partitions to disk if memory is short | - | no gain while everything fits into memory |
| 61 | Compiler | Write into the code what Clang does better than GCC | E087 | open for the rest of the gap: wide tuples, and a small part for dense duplicates (E089) |

Sources found by a search and read only as abstract or summary: Boether et al., PVLDB 16 (2023); Fogli et al., PVLDB 17 (2024); Zhao et al., SIGMOD 2025; Qiao et al.,
PVLDB 19 (2026); arXiv 2412.16323. Read them before an experiment uses them.

## Bounds from the profile of the 22 TPC-H queries (2026-12-26, state of E081, both settings on, scale factor 10, 16 threads)

Raw data: `experiments/084-dense-aggregate-loops/raw/profile-before/`. The classes come from the names of the functions, so they are approximate. The column "E078" is
the profile before (`experiments/078-right-semi-anti-join/raw/profile/`). The shares of the other parts grow, because the total time got smaller.

| Part of the CPU time | E078 | E081 | What it bounds |
|---|---|---|---|
| Scan and decompression | 22.3 % | 25.6 % | nothing here; only fewer scanned rows help |
| Kernel | 13.3 % | 16.1 % | page faults, mostly from reading the file |
| Our joins and aggregation | 8.5 % | 14.8 % | aggregation input 5.2 % (E084), probe 2.9 %, build of the dense table 1.5 %, key packing 0.9 % |
| Filters that joins send to the scans | 5.9 % | 6.3 % | nothing known: the filters are exact already |
| DuckDB's row format and hashing | 9.9 % | 3.8 % | queries 10, 16 and 22 |
| DuckDB's aggregation | 10.1 % | 2.6 % | mostly query 1, with 4 groups |
| DuckDB's joins | 1.2 % | 1.0 % | queries 16, 20, 22 |
| Other | 28.8 % | 29.8 % | strings, comparisons, copies |
