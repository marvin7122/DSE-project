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
| | Prefetching the end of every run of duplicate keys in the dense table | Chen et al. 2004 | kept, E109: `dense_duplicates` -5.6 %, `dense_skewed` -5.2 % (1 thread) |
| | Prefetching of the stored build rows | profile | rejected, E085: no effect |
| | Text values in the build tuple instead of the row | - | rejected, E091: sparse keys with a text +26 % with one thread, +5 % with 16 (wider tuple) |
| | `always_inline` on the hot loops, aligned functions and loops | E091 | rejected by rule, E092: `sparse_duplicates` stable and 7 % faster, but one shape still moves by 14 % |
| | The same, judged with one process per shape | E092 | rejected for good, E093: one shape +7.2 % with one thread, a copy of the baseline +7.6 % on the same shape |
| | Collected build tuples in blocks on huge pages | E093 | kept, E094: lineitem with orders -22.5 % with one thread, +4.5 % with 16; TPC-H -1 to -2 % |
| | Two or three build values packed into one 64-bit word by column statistics | E096 | kept: `dense_orders_three_columns` -6 % with 1 thread, -33 % with 16, memory -32 %; only 4 TPC-H joins qualify |
| | Build values that do not fit into the payload word in the upper bits of the key word | E097 | not implemented: no join of the shapes or of TPC-H would get a smaller tuple |
| | Unpack packed values in loops that the compiler vectorizes | E098 | kept, E104 (over five code layouts): `dense_orders_three_columns` -17.5 % (1 thread), -10.4 % (16), no other shape above +0.32 %; E100 had not kept it, `sparse_text` +2.02 % in one binary |
| | Small blocks again where glibc keeps them (one thread only, or after 32 MiB per thread) | E095 | rejected: 16 threads -4 % and -1 % on lineitem with orders, peak memory of query 9 +16 % |
| | Order the probe side by partition | Balkesen et al. 2013 | kept by rule, E036, E056, E057: about half the time for two large joins, slower for small ones |
| | Tuples inside the bucket | Ross 2007 | kept, E072: sparse unique keys -37 % (one column) |
| | Lower fill level of the bucket table (at most 25 % for wide tuples, or 50 % for all) | E101 | rejected by rule: `sparse_three_columns` -3 % with 1 thread, +12 % with 16 (25 %); no shape changes (50 %), but the refused sizes near 75 % run faster |
| | No refusal of unique keys by row count: at most 50 % fill, or chains of 128 buckets | E102 | rejected by rule: refused sizes 10 to 22 % faster in the mean, but each has a case above the limit (50 % fill also costs time and up to 37 % memory) |
| | Chains of 128 buckets for narrow tuples only | E103 | rejected by rule: refused sizes 24 to 28 % faster if all probe rows match, 2.3 times slower if one in ten matches and no filter runs before the join |
| | A filter for absent keys in the bucket table: a byte per bucket for passed keys, a Bloom filter per home bucket, or the filter chosen per thread by the miss share | E107, E108, E111, E113, E119, E120; Boost `unordered_flat_map`, Birler et al. | kept (E120). Before: rejected by rule (E108, E113, E119). E111: the adaptive filter's loss on full matches in E108 was compiled code, not the filter. E113 repaired it (0.50 / 0.60 of the time on few matches, 1.00 / 0.97 on all match) and failed on `sparse_duplicates`, 1 thread, +4.4 %, a shape that does not use the filter: another loop was compiled worse. The `SEMI` test has since left the match loop (E115). E119, on top of that: that shape is back to 0.995, rejected by two 16-thread cases of 15 to 35 ms (1.036 and 1.079) E120, the same source judged per query with enough rounds: kept, few matches 0.77 / 0.81 of the time, TPC-H unchanged |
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
| | Huge pages for all of DuckDB's memory (allocators of DuckDB and glibc) | E098 | rejected by the measured bound: TPC-H 0.99 to 1.00, shapes not faster, peak memory +6 to +23 %; an extension cannot switch jemalloc's pages |
| | Huge pages for tables that glibc keeps on small pages | E098 | rejected by the measured bound: query 9 with one thread -1.4 % |
| Better algorithm by data | Three tables chosen by the keys | - | kept, E067, E072, E073 |
| Parallelism | Partitioned build | paper | kept, E005 |
| | Small work packages for the probe | Leis et al. 2014 | kept, E035: 6 to 12 times faster with 16 workers |
| | At most one own build thread per core | E086 | kept, E088: shapes with 32 threads -1 to -13 %, TPC-H -4 % |
| | One check of the capacity per match instead of `push_back` | E087 | kept, E089: sparse duplicates -14 % with one thread, -6 % with 16 |
| | The join type as a template parameter of the match loop, so that no match is tested for a semi join | diagnosis of E113 | kept (E115, judged in E117): `sparse_duplicates` -9 % with one thread, -4 % with 16; TPC-H 0.997 and 0.992 |
| | One check of the capacity per chunk in the build | profile | kept, E090: lineitem with orders -3 to -5 % with one thread |
| | Two threads per core | - | measured, E086: DuckDB -10 %, extension -5 %; the lead falls from 27 to 23 % |
| | Number of partitions by the size of the build side | - | kept, E063: TPC-H from -1.6 to -4.7 % against DuckDB |
| More queries profit | Several key columns | - | kept, E076: query 9 -11 % |
| | Semi joins | - | kept, E077: single semi join -40 % against DuckDB |
| | Semi and anti joins that return the build side | - | kept, E078: query 4 -33 %, query 21 -15 % |
| Beyond the join | Aggregation on dense keys in arrays, shared by all threads | Barber et al. 2014 | kept as an option, E081: query 18 -60 %, TPC-H -13.1 % |
| | One loop per kind of column in this aggregation | profile | kept, E084: query 18 -9 % with one thread, -5 % with 16 |
| | Plain instead of atomic operations in this aggregation | E098 | stopped by the rule after a throwaway, E099: query 18 -3.1 % (16 threads, within the noise), below 5 % |

## Open techniques, in the order of the next tests (E098, 2026-12-27)

Bound: the largest possible gain, from the profile below (share of CPU time, 16 threads unless stated). Chance and effort are estimates: high, medium, low.
Order: bound times chance, TPC-H first, then the shapes.

| Rank | No. | Technique | Bound: TPC-H | Bound: shapes | Chance | Effort |
|---|---|---|---|---|---|---|
| 4 | 55 | Probe side ordered by partition, in the extension | part of the probe, 4.8 % | sparse shapes, one thread: about half of 62 to 75 % (E036) | low | high |
| 5 | 12 | Partition the tuples while they are collected | below 0.25 % | sparse shapes 6 to 14 %, one thread 2 % | medium | medium |
| 6 | 64 | Unpack packed values without a test per row in memory | below 0.25 % (4 joins) | `dense_orders_three_columns` 11 %, one thread 17 % | kept, E104: -10 %, one thread -17 % | low |
| 8 | 11 | Write the dense table while the rows arrive | part of collect and build, 2.7 % | `dense_orders_three_columns` 35 % | low | high |
| 9 | 30 | Data and threads of one L3 cache kept together (replaces 8) | 8 % | `dense_duplicates`, `dense_skewed` 30 % | low | high |

Idea 62 was bounded by a throwaway in E099 and is out. Idea 5 is out for integer keys by the count of E105, idea 63 by the bound of E106. Pass rules of the others in `experiments/098-fresh-bounds/README.md`.

### Bounds of the other open ideas (E098)

| No. | Bound and verdict |
|---|---|
| 1 (values of the dense table with fewer misses) | TPC-H 0.7 % (`place_unique_values`), all builds 1.3 %; open, low |
| 2, 36, 37, 38, 39 (AVX-512, cheaper or SIMD hash, perfect hash, unrolled probe) | all inside the probe (TPC-H 4.8 %), which waits for the bucket line; below 1 % of TPC-H; out |
| 3 (join and aggregation in one step) | DuckDB's aggregation is 2.5 %, mostly without a join below; low |
| 4 (read build columns late) | DuckDB's row format is 3.0 %; which values are dropped later was not counted; the shapes need all of them |
| 6 (32-bit distance keys) | no shape has such keys and TPC-H tuples already take 16 bytes; out |
| 7, 24, 41 (interleaved probes, fingerprints, branches) | chains have mostly one bucket and the probe has no branch on the match; out |
| 25 (fill level) | measured in E101: no gain on the shapes. Open: builds near a fill level of 75 % are refused; E102 and E103 tried three fixes and kept none |
| 9, 28, 50, 51 (build side, predicate transfer, block skipping, join order) | cannot be computed from samples: needs counts of the rows that each change would remove |
| 10 (new tables in `hash_join` of the library) | none for DuckDB |
| 13, 44 (populate pages, return memory later) | inside the kernel (14.7 %, mostly reading the file); not separable with hidden kernel addresses |
| 14 (writes past the cache) | done: the copy into partitions uses streaming stores |
| 15 (DuckDB's scheduler for the build) | starting threads is kernel time; cannot be computed |
| 17, 18 (short text in the tuple, keys and values apart) | at most DuckDB's row format, 3.0 %; `sparse_text` row gather 30 %; needs dictionary codes; open, low |
| 19, 45, 46 (1 GiB pages, huge pages, fewer partitions than the TLB) | huge pages measured: nothing to gain; out |
| 21, 22 (no prefetch for small tables, no compaction) | instructions only, below 0.5 % of TPC-H; out |
| 23, 26, 27 (equal neighbours, merge join, table of frequent keys) | the dense probe of sorted keys has few DRAM fills; below 1 % of TPC-H; out |
| 29 (factorized results) | no TPC-H join returns more rows than its probe side; out |
| 33, 40 (BOLT, compiled joins) | cannot be computed from these counters |
| 34 (`min`, `max`, `avg` in the dense aggregation) | no large aggregation of TPC-H left qualifies; out |
| 42, 43 (compressed or deduplicated build tuples) | at most collect and build, 2.7 % of TPC-H; low |
| 47, 48, 49 (join left out, early stop, table reused) | DuckDB has the join elimination, semi joins stop early, no two large joins of TPC-H build the same table; out |
| 52 (several tables in one loop) | part of the copies between joins (`memmove` and string copies below 2 %); low |
| 53, 54, 56 (adaptive choices, overlapped builds) | cannot be computed; robustness or wall time only |
| 57 (counters of threads in one line) | the shared counters are the data itself, see 63 |
| 58, 59 (chunk size, spilling) | fixed by DuckDB, not needed; out |
| 61 (what Clang does better) | TPC-H the same with Clang (E087); out for TPC-H |
| 66 (tables below the mmap threshold on huge pages) | measured: query 9 -1.4 % with one thread; out |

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
| 20 | Probe | Prefetching in the dense table for keys in random order | Chen et al. 2004 | first; in the path with duplicate keys range ends and values are prefetched, in the path with unique keys nothing (E109); kept: the last value of every run is requested too (E109); the values of unique keys: no gain |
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
| 62 | Aggregation | Fewer locked instructions in the dense aggregation (`lock xadd`, `lock or` in `Sink`) | E098 | out, E099: without them query 18 was only 3.1 % faster (median, within the noise). E124: open again for one thread (`Sink` is 27 % of query 18), since any resolved gain counts. E126 bound with 1 thread: query 18 -3.3 %, query 13 -3.2 %; worth an implementation. E127: kept, only with 1 thread (query 18 -3.6 %, query 13 -3.3 % with 1 thread) |
| 63 | Build | Grouped dense build without counters that all threads add to | E098 | 60 % of the counting loop is one `lock xadd`; E106: stopped after the bound, plain additions in place of locked ones gain at most 1.6 % with 16 threads |
| 64 | After the join | Unpack packed values in a loop without `std::optional` in memory | E098 | `read_packed_values`; kept, E104 (E100 had not kept it) |
| 65 | Aggregation | Find runs and add them in one pass | E098 | `find_runs` fills a vector for the next loop; E110: rejected, query 18 -0.6 % with one thread, query 13 +7.6 % |
| 66 | Address translation | Tables below the mmap threshold on huge pages | E098 | 55 % of the TLB misses of query 9 with one thread, but only 1.4 % of its time |
| 67 | Probe | Short string keys as integers: if every build key has at most 7 bytes, key and length fit into 64 bits, and a longer probe string cannot match | E105 | open, bound: q22 -16 % with one thread if the join were free; chance low, effort high |
| 68 | Before the join | A bitmap of one key column for the scan when the join has several key columns | E112 | E114: rejected by one rule; E116: kept, query 9 -22 % and query 20 -24 % with 1 thread |
| 69 | Aggregation | The dense aggregation returns only the groups that pass the `HAVING` | E112 | E118: rejected, nothing moved in query 18. E121: conditions on states move, stopped at its bound (-5.1 %, asked for more than 8 %). E122: kept, conditions word by word (q18 -14.9 % with 1 thread) |
| 70 | Data size | Integer build columns stay in the tuple beside a row number for the text columns | E112 | kept, E125: `dense_three_columns` -23 to -25 %; no TPC-H query takes the path |
| 71 | Before the join | SIMD (AVX-512) lookup in the pushed bitmap filter | E112 | out: 2.5 times slower than DuckDB's scalar loop (microbenchmark) |
| 72 | Before the join | Choose per join whether to send the bitmap filter | E112 | out: the best choice per query gains at most 0.5 % of TPC-H |
| 73 | Probe | Read a single key column without copying it into `PackedKeys` | E124 | E126 bound: query 21 -3.9 % with 1 thread. E127: kept (query 21 -5.0 % with 1 thread). Only the right semi and anti joins copy a single key column (queries 4, 20, 21) |
| 80 | After the join | Return text columns of the build side as dictionary vectors, as DuckDB's perfect hash join | E128, E129 | open, bound proven, NO-GO by the rule: queries 99, 62, 22 from 1.91, 1.55, 1.31 of DuckDB to 1.05, 1.02, 1.00 (1 thread). Needs a limit of build rows (2^17) and likely a parallel fill: three short queries stay 3 to 4 % slower |
| 81 | Probe | Several keys in the semi and anti joins that return build rows | E128 | open, bound: 370 ms of 37 s of TPC-DS with 1 thread, all in query 78; effort medium |
| 82 | Probe | Left and right outer joins | E128 | open, bound: 510 ms (1.4 %) of TPC-DS, queries 78, 75, 5, 80; effort high |
| 83 | Probe | Keys where NULL equals NULL in inner and semi joins (`INTERSECT`) | E128 | open, bound: 387 ms (1.1 %) of TPC-DS, all in query 14; effort medium |

Sources found by a search and read only as abstract or summary: Boether et al., PVLDB 16 (2023); Fogli et al., PVLDB 17 (2024); Zhao et al., SIGMOD 2025; Qiao et al.,
PVLDB 19 (2026); arXiv 2412.16323. Read them before an experiment uses them.

## Bounds from the profile of the 22 TPC-H queries (2026-12-27, state of E096, both settings on, scale factor 10, 16 threads)

Raw data: `experiments/098-fresh-bounds/raw/results/`; class names by `experiments/098-fresh-bounds/raw/classify.py`, so they are approximate. The shapes
and each query are in `experiments/098-fresh-bounds/README.md`.

| Part of the CPU time | E078 | E081 | E096 | E096, 1 thread | What it bounds |
|---|---|---|---|---|---|
| Scan and decompression | 22.3 % | 25.6 % | 24.9 % | 28.3 % | nothing here; only fewer scanned rows help |
| Kernel | 13.3 % | 16.1 % | 14.7 % | 10.0 % | page faults, mostly from reading the file |
| Our joins and aggregation | 8.5 % | 14.8 % | 14.2 % | 12.6 % | dense aggregation 6.6 %, probe 4.8 %, collect 1.4 %, build 1.3 % |
| Filters that joins send to the scans | 5.9 % | 6.3 % | 6.3 % | 7.2 % | nothing known: the filters are exact already |
| DuckDB's row format and hashing | 9.9 % | 3.8 % | 3.0 % | 2.3 % | queries 10, 16 and 22 |
| DuckDB's aggregation | 10.1 % | 2.6 % | 2.5 % | 2.7 % | mostly query 1, with 4 groups |
| DuckDB's joins | 1.2 % | 1.0 % | 1.0 % | 1.1 % | mark joins (q16, q20, q22), a left join (q13) |
| Other | 28.8 % | 29.8 % | 33.3 % | 35.8 % | strings, comparisons, filters of the scans, copies |
