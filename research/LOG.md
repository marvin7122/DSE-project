# Optimization log

One entry per experiment, newest at the bottom. Protocol: `PROTOCOL.md`. Each entry links its artifact directory.

## First loop (2026-12-13, branch `autoresearch`), superseded

Its baseline and E001a (tuple storage without zero-initialization, build 9.8 % faster) used 7'207'200 tuples, ten times
the paper's table size, so the loop was restarted. The raw runs stay on the branch and on the server.

## E000 baseline (2026-12-14)

Directory entries hold tuple positions. A/A noise is below 2 % for every KPI. `experiments/000-baseline/`.

## E002 tuple addresses in the directory (2026-12-14): kept

probe_hit_m1 -10.4 %, probe_hit_m8 -7.6 %, probe_half -4.9 %, others same. `experiments/002-directory-addresses/`.

## E003 tuple storage without zero-initialization (2026-12-14): kept

build_fresh -6.9 %, build_reused -7.4 %, probes same. The first run showed the opposite, because the build KPI mixed
fresh and reused memory; the harness was fixed first. `experiments/003-uninitialized-tuple-storage/`.

## E004 huge pages for the directory and the tuples (2026-12-14): kept

probe_hit_m8 -50 %, probe_hit_m1 -29 %, probe_half -20 %, probe_miss -9 %, build_fresh -33 %, build_reused -6 %.
Level-2 TLB misses of `kpi_bench` in user space: 76.6 to 6.0 million. `experiments/004-huge-pages/`.

## Figures after E004 (2026-12-14)

Both tables with huge pages: at 16 matches per key, 18.2 ns per probe (unchained) against 92.3 ns (chained).
`experiments/010-figures/`.

## E005 partitioned parallel build (2026-12-14): kept, new feature

Single-threaded KPIs same. Peak 11.6 GB/s with 8 threads and 64 partitions. Collection slows down with more threads and
partitions. `experiments/005-parallel-build/`.

## E006 linked chunks in the tuple collection (2026-12-14): kept

build_parallel16 -58 %, build_parallel8 -26 %, others same. Peak throughput 11.6 to 13.0 GB/s.
`experiments/006-linked-chunks/`.

## E007 chained table with an atomic build (2026-12-14): kept, new competitor

Unchained KPIs same. The stronger competitor probes 16 matches in 75.3 ns (was 92.3), so the unchained table is 4.0
times as fast, not 5.1 times. Figure 12 is not reproduced: the chained build reaches 17.3 GB/s with 8 threads, the
unchained build 12.9 GB/s. `experiments/007-atomic-chained-build/`.

## E008 prefetch the target range of a partition (2026-12-14): rejected

All KPIs same; code reverted, patch kept. `experiments/008-prefetch-partition-target/`.

## E009 partition the single-threaded build (2026-12-14): kept

build_reused -37 %, build_fresh -31 %, others same. `experiments/009-partition-single-threaded-build/`.

## E011 build throughput by table size (2026-12-14): answered

Figure 12 depends on the table size, which the paper does not state. With 7'207'200 tuples the unchained build is faster
(7.5 against 5.8 GB/s at 8 threads) and peaks at 8 threads, as in the paper; with 720'720 tuples the chained build is
faster. `experiments/011-build-throughput-by-size/`.

## E012 limit of the parallel build (2026-12-14): answered

7'207'200 tuples: the memory bandwidth; 8 threads move 54 GB/s, as many as a plain copy. 720'720 tuples: 8 threads on
two L3 caches take 15 % longer than on one, and the memory is close to its limit as well. More threads cannot help, fewer
bytes per tuple can. `experiments/012-parallel-build-limit/`.

## E013 Robin Hood table (2026-12-14): kept, second competitor

Unchained against Robin Hood: 2.3 against 20.0 ns per probe without matches, 10.2 against 21.6 ns with one match, 18.3
against 67.4 ns with 16 matches. Both `kpi_bench` binaries are identical, but the decision rule called one KPI better:
a false positive, see E018. `experiments/013-robin-hood-table/`.

## E018 false positives of the decision rule (2026-12-14): answered, rule changed

200 runs of one binary, as 20 comparisons with itself: 4 of 160 verdicts were not "same", the largest at 3.2 %, after a
3.7 % one in E013. The threshold rises from 2 to 4 %. All kept experiments still pass, because each has a change of at
least 7 %. `experiments/018-decision-rule-false-positives/`.

## E014 `hash32` for 32-bit keys (2026-12-14): kept as a function, not used by the tables

0.37 against 0.55 ns per hash. With dense keys, 1.02 % of the absent keys pass the Bloom filter instead of 0.64 %.
`experiments/014-hash32/`.

## E017 streaming stores in the tuple collection (2026-12-14): rejected

All build KPIs worse (build_parallel8 +22 %, build_reused +48 %), because the partitioned tuples leave the L3 cache. With
7'207'200 tuples the build is 14 % faster and reads 47 bytes less per tuple, so a switch by size is a new item (E021).
`experiments/017-streaming-collection/`.

## E019 noise of `probe_hit_m1` (2026-12-14): answered, 9 rounds instead of 5

The time depends on something that each process draws at its start; neither the virtual address nor the binary file is the
cause, the physical pages are the likely one. With 9 runs per side, at most 0.01 % of the verdicts of a KPI are false
instead of 0.5 %. `experiments/019-probe-noise/`.

## E020 KPI for a large parallel build (2026-12-14): added

`build_parallel8_large_ns_per_tuple`, 7'207'200 tuples: 4.20 to 4.24 ns in 100 runs, no false verdict in the resampling.
`experiments/020-large-build-kpi/`.

## E021 streaming stores beyond the cache size (2026-12-14): kept

build_parallel8_large -10.7 %, all others "same", although the four small builds are 0.4 to 1.7 % slower.
`experiments/021-streaming-switch/`.

## E015 linking instead of copying large tuples (2026-12-14): kept, tables generic over the tuple size

All KPIs same. Linking builds faster at every size (256 bytes: -63 % with 1 thread, -29 % with 8), copying probes faster
at every size (16 matches: about 4 times). With one match per probe, the copy pays off from 0.3 probes per build tuple
at 32 bytes and from 9.2 at 256 bytes. `experiments/015-large-tuples/`.

## E016 sweep of chunk and partition size (2026-12-14): answered

Partitions of 128 KiB stay. Chunks of 16 KiB instead of 4 KiB are a candidate (build_fresh -8.4 %, build_reused -5.0 %,
build_parallel8 +3.9 % in the sweep), tested in E022. `experiments/016-chunk-and-partition-size/`.

## E022 small chunks of 16 KiB (2026-12-14): kept

build_fresh -8.3 %, build_reused -5.0 %, others "same". Cost: build_parallel8 is 3.7 % slower, below the threshold but
seen twice, and the chunks take four times as much memory at least. `experiments/022-chunks-of-16-kib/`.

## E025 rule for small gains (2026-12-14): rule changed

Every reliable improvement counts, no matter how small: B has to win 74 of 81 pairs of runs. Slowdowns below 4 % are
reported as "slower" and do not forbid a change. Identical programs pass in about 1 of 100 experiments.
`experiments/025-rule-for-small-gains/`.

## E023 switch to streaming stores by the collected tuples (2026-12-14): rejected

build_parallel8_large +8.5 %, all others same, in two runs. The slowdown of build_parallel8 in E022 has another, unknown
cause. `experiments/023-switch-by-tuples/`.

## E026 prefetching, measured again (2026-12-14): kept

build_reused -6.1 %, build_fresh +3.2 % ("slower"), all others same. E008 could not see the gain, because the
single-threaded build had no partitions then. `experiments/026-prefetch-again/`.

## E027 sweep of the limit for streaming stores (2026-12-14): answered, 32 MiB stays

An earlier switch makes the large build 2.4 to 5.3 % faster, but every earlier limit makes a smaller build at least 9 %
slower. `experiments/027-streaming-limit/`.

## E024 figures with the final code (2026-12-14): answered

Unchained build with 7'207'200 tuples and 8 threads: 7.56 to 8.77 GB/s (+16 %) since E011. Large builds with 1 and 2 threads
got 5 to 15 % slower, which no KPI covers; next item E028. `experiments/024-final-figures/`.

## E028 streaming stores only from 4 workers on (2026-12-14): kept

`build_parallel1_large` -24.8 %, `build_parallel2_large` -14.8 %, all others "same". The new KPIs cover the loss
that E024 saw; with fewer than 4 workers the tuples stay in ordinary stores. `experiments/028-streaming-from-4-workers/`.

## E029 five instructions on the filter path (2026-12-14): kept

`probe_miss_ns` -23.4 %, `probe_half_ns` -9.3 %, `probe_hit_m1_ns` -6.7 %, `probe_hit_m8_ns` -3.1 %, all builds
"same". `count_matches` is inlined and loads the directory entry once, so the filter segment drops from 8
instructions and a branch to 7; the paper's 5 needs hand-written assembly and was not bought at that price.
`experiments/029-five-instruction-filter/`.

## E037 one CRC digest per 64-bit key (2026-12-22): kept

`probe_miss_ns` -17.9 %, `probe_half_ns` -9.3 %, `probe_hit_m1_ns` -7.3 %, `build_fresh` -4.4 %, large builds with 1 and
8 workers -1.2 and -0.3 %, all others "same". All four TPC-H joins of E033 are probed 7 to 12 % faster. The filter lets
0.68 % instead of 0.65 % of the absent keys pass. `experiments/037-single-crc-hash/`.

## E045 compare the first two tuples of a slot without a branch (2026-12-22): kept

`probe_hit_m1_ns` -17.1 %, `probe_half_ns` -10.6 %, all others "same"; branch misses per probe with one match 0.70 to 0.20.
TPC-H keys: two joins 30 % faster, one unchanged, `orders_lineitem` 7.9 % slower for an unknown reason. Two variants
rejected. `experiments/045-branch-free-scan/`.

## E040 stored build hashes (2026-12-22): rejected

No KPI better, `build_parallel16_ns` +4.7 %. Computing the hash is not what makes small builds slow.
`experiments/040-stored-build-hashes/`.

## E046 small builds without partitions (2026-12-22): rejected

`build_fresh_ns` +42 %, `build_reused_ns` +62 %, although both passes prefetch in blocks. Partitions pay off even for a
table that fits into the L3 cache. `experiments/046-direct-small-build/`.

## E031 skewed keys (2026-12-22): answered

The unchained table is the fastest table in all cases with skew, up to 22 times faster than the chained table with
720'720 tuples. A frequent key does not fill the Bloom filter of its slot. Robin Hood builds take quadratic time in the
tuple count of the most frequent key. `experiments/031-skew-workloads/`.

## E032 input order (2026-12-22): answered

Input that is sorted by key makes chained probes with 8 matches up to 56 % faster and does not change the unchained probe.
A key with 10 % of the tuples does not delay the parallel unchained build. `experiments/032-input-order/`.

## E033 TPC-H keys (2026-12-22): answered

Before E037, the unchained table was 5 to 28 % faster than the chained table on four TPC-H joins; Robin Hood was the
fastest table for part-lineitem. `experiments/033-tpch-key-trace-replay/`.

## E034 hash join operator (2026-12-22): kept, new feature

Including the build, the unchained table has the highest throughput in 11 of 12 cases. Beyond the L3 cache, Robin Hood has
the fastest probe with one match. `experiments/034-hash-join-operator/`.

## E039 batched probe with a candidate list (2026-12-22): kept

Blocks of 32 keys save 5 to 33 % if at least half of the probes match, and cost 39 to 81 % if none matches.
`experiments/039-batched-probe-tuning/`.

## E042 Swiss table (2026-12-22): kept, third competitor

Its build is 34 % faster than the unchained build, but probes without a match take 3.2 times and probes with 8 matches 2.9
times as long. `experiments/042-swiss-table/`.

## E047 partition size, measured again (2026-12-22): rejected, 128 KiB stay

64 KiB: `build_fresh_ns` +7.3 %, `build_reused_ns` +5.9 %. 256 KiB: `build_fresh_ns` -1.8 %, `build_reused_ns` +5.5 %.
`experiments/047-partition-size-again/`.

## E048 reserved join output (2026-12-22): kept

The join with matches gets 2 to 14 % faster for all tables. `experiments/048-join-output-buffer/`.

## E049 join output without a branch per match (2026-12-22): rejected

The unchained join gets 6 to 62 % slower. `experiments/049-branch-free-join-output/`.

## E050 and E051 join probes in blocks, chosen by the filter (2026-12-22): kept

With hit rates of 0.5 and more, the unchained join gets 7 to 27 % faster. Without matches, it gets 2 to 6 % slower.
`count_matches_batched` gets 2 to 5.5 % slower. `experiments/050-batched-join/`, `experiments/051-adaptive-join-probe/`.

## E052 join output in a local buffer (2026-12-22): rejected

3 to 13 % faster in most cases with hit rates from 0.25 on, 3 to 8 % slower in most cases below.
`experiments/052-join-output-in-registers/`.

## E035 parallel probe of the hash join (2026-12-22): kept, new feature

`parallel_hash_join` is 5.1 to 6.4 times faster with 8 workers and 6.0 to 11.6 times with 16, for the unchained table.
`experiments/035-hash-join-parallel-probe/`.

## E030 final figures (2026-12-22): answered

All figures and the realistic workloads, measured with commit dd96d2f. The unchained probe is the fastest in Figures 3 and
5; the chained build stays faster for 720'720 tuples with up to 8 threads. `experiments/030-final-figures-after-e029/`.

## E053 repeated probe keys (2026-12-22): answered

Reusing the count of the key before makes single probes with the keys of orders-lineitem 47 % faster and costs at most 2 %
for other TPC-H joins. The slowdown of this probe by E045 stays unexplained. `experiments/053-repeated-probe-keys/`.

## E054 reuse of repeated keys in the join (2026-12-22): rejected

The unchained join over orders-lineitem gets 44 % slower, because the reuse replaces the probe in blocks.
`experiments/054-reuse-in-the-join/`.

## E055 runs of equal keys inside the block probe (2026-12-22): kept

The unchained join over filtered orders-lineitem gets 27 % faster, over orders-lineitem 5 % (within the effect of the
program layout). `experiments/055-runs-in-the-block-probe/`.

## E041 hot and cold data of the tuple collector (2026-12-23): kept

Large builds with one thread get 6.7 % faster, with 8 threads 0.8 %; with 2 threads they get 0.7 % slower.
`experiments/041-collector-hot-metadata/ab.csv`.

## E043 unchained table with 32-bit keys (2026-12-23): kept as a feature

Single probes with a match are 21 % faster with 720'720 tuples and 2 to 3 % with 7'207'200. With 720'720 dense keys, twice as
many absent keys pass the filter. The table with 64-bit keys is unchanged. `experiments/043-narrow-key-tables/`.

## E044 automatic choice between linked and copied tuples (2026-12-23): kept as a feature

A cost model from older measurements chooses the faster table, or one at most 5 % slower, in 67 of 72 joins. Its mean
regret is 1.1 %; always copying has 33.5 %. `experiments/044-auto-storage-choice/`.

## E036 probe side ordered by hash partition (2026-12-23): kept as a separate function

The choice depends on the size of the build side. TPC-H at scale factor 10: customer-orders 46 % and part-lineitem 56 %
faster, filtered orders-lineitem 8 % slower. At scale factor 1, three of the four joins get 20 to 54 % slower. `hash_join`
does not use it. `experiments/036-partitioned-probe-join/`.

## E056 join that chooses itself whether to partition the probe side (2026-12-23): kept as a separate function

`unordered_hash_join` partitions for large tables with scattered, matching probe keys. It is at most 10 % slower than the
better choice in 11 of 12 new cases, and halves the time of customer-orders and part-lineitem at scale factor 10.
`experiments/056-choose-partitioning/`.

## E057 and E058 parallel join with a partitioned probe side (2026-12-23): kept as a separate function

`parallel_partitioned_hash_join` is 14 to 37 % faster than `parallel_hash_join` on customer-orders and part-lineitem at scale
factor 10 with 4 and 8 workers. With 16, only part-lineitem gains (14 %). The partitioning is the limit; full cache lines with
streaming stores (E058) make it faster with several workers and slower with one, so one worker does not use them.
`experiments/057-parallel-partitioned-join/`, `experiments/058-streaming-partitioning/`.

## E059 why probes with 32-bit keys are faster (2026-12-23): answered

Not the table is faster, but the list of probe keys is half as large and evicts less of a table that just fits into the L3 cache.
The table with 64-bit keys gains the same if the probe keys are stored with 4 bytes. `experiments/059-narrow-probe-reason/`.

## E060 DuckDB extension that replaces joins (2026-12-23): works

An extension for DuckDB 2.0.1 replaces inner joins on one integer key by a join with the unchained table, without a change of DuckDB.
38 queries, among them all 22 of TPC-H, return the same results as DuckDB's join. `experiments/060-duckdb-extension/`.

## E061 Faster build and scan filters for the DuckDB extension (2026-12-23): kept

The first version of the extension made the TPC-H queries 11 to 20 % slower than DuckDB's join. Partitioning blocks of build tuples
without an intermediate copy, build tuples of 16 instead of 32 bytes, and filters for the scan of the probe side turn this into 1 to 7 %
faster. `experiments/061-extension-build-and-filter/`.

## E062 DuckDB with and without the unchained join (2026-12-23): answered

Scale factor 10, one thread: single joins 15 to 30 % faster than with DuckDB's join, the 22 TPC-H queries 2.5 %. With 16 threads the
total does not change (-0.2 %; this replaces the 3 % of E061). Joins with dense keys at scale factor 1 are 3 to 5 times slower, because
DuckDB uses an array there. `experiments/062-duckdb-evaluation/`.

## E063 Partition count of the DuckDB extension (2026-12-23): kept

With 16 threads, the fixed 1'024 partitions made small tables slower to build than with one thread. With one partition per 65'536
tuples, the 22 TPC-H queries at scale factor 10 with 16 threads take 4.7 % less time than with DuckDB's join; before, 1.6 % in the same
run. `experiments/063-extension-partition-count/`.

## E064 Output columns in the build tuple of the DuckDB extension (2026-12-25): kept

If a join outputs one build column of at most 8 bytes besides the key, the tuple holds the value instead of the address of a row. With 16
threads, part-lineitem takes 30 % less time than before and than DuckDB's join, and unique keys 23 % less than before. The sum of the
22 TPC-H queries does not change. `experiments/064-extension-columns-in-tuple/`.

## E065 Matches of the DuckDB extension without a copy (2026-12-25): rejected

Output chunks that refer directly to the list of matches make the join 1 to 2 % slower with one thread and change nothing with 16.
`experiments/065-extension-match-output/`.

## E066 Build key of the output from the probe side (2026-12-25): kept

The extension stored the join key in the rows and read it back for every match, even if the query used no build column. The key now comes
from the probe side: 23 to 30 % less time with 16 threads for two of three joins without a build column, 1.2 % for the TPC-H queries.
`experiments/066-extension-key-from-probe-side/`.

## E067 Table without hashing for dense keys (2026-12-25): kept, deviates from the paper

A bitmap with counts turns a key into a position (concise array table of Barber et al.). In the DuckDB extension, single joins at scale
factor 10 take 43 to 70 % less time than before and 49 to 81 % less than with DuckDB's join; the 22 TPC-H queries with 16 threads
10.8 % less. `experiments/067-dense-key-table/`.

## E068 Unused bit pattern for NULL in the build tuple (2026-12-25): kept

One NULL among 8 million build rows no longer costs another memory access: 146 instead of 193 ms. `experiments/068-null-marker/`.

## E069 Less work around the probe in the DuckDB extension (2026-12-25): kept

Keys are read directly from the column, and probe columns are passed on without a list of rows if every row matches once. Up to 30 % less
time for single joins. `experiments/069-operator-overhead/`.

## E070 Two or three build columns in the tuple (2026-12-25): kept for E072

Alone, no clear gain: 5 % less time for sparse keys, 26 % more for a dense build side with 15 million rows.
`experiments/070-several-columns-in-tuple/`.

## E071 Key range while the build side is collected (2026-12-25): kept

One pass over the build tuples less: 5 % less time for that dense build side. `experiments/071-key-range-while-collecting/`.

## E072 Buckets of one cache line for unique, sparse keys (2026-12-25): kept, deviates from the paper

One access to main memory per probe instead of two: 37 % less time with one build column and 26 % with three. DuckDB's join is slower
in all ten join shapes of the test. Duplicates keep the unchained table. `experiments/072-bucket-table/`.

## E073 Limit for the dense table (2026-12-25): kept

At most 128 instead of 32 possible keys per tuple; query 3 gains 10 %. Huge pages for the collected tuples do not help.
`experiments/073-dense-limit/`.

## E074 No bitmap for keys without gaps (2026-12-25): kept

Part-lineitem at scale factor 1 with one thread takes 17 % less time, as long as with DuckDB's array.
`experiments/074-keys-without-gaps/`.

E067 to E074 together, scale factor 10, against DuckDB's join: single joins 67 to 89 % less time with one thread and 58 to 85 % with 16;
the 22 TPC-H queries 7.2 and 10.6 %. Query 21 stays 4 to 6 % slower.

## E075 Instruction set of the extension and of DuckDB (2026-12-25): answered

AVX-512 through the compiler alone brings nothing. With DuckDB compiled for the same processor, the lead over its join changes by at most 2
percentage points at scale factor 10, so it comes from the tables. `experiments/075-instruction-set/`.

## E076 Joins on several key columns (2026-12-25): kept

The columns are packed into one 64-bit key with the ranges from DuckDB's statistics. The join of lineitem with partsupp takes half the time of
DuckDB's join, and TPC-H query 9 takes 11 % less than before. `experiments/076-several-key-columns/`.

## E077 Semi joins (2026-12-25): kept

One tuple per key is enough for a semi join. A semi join of lineitem with orders takes 40 % less time than with DuckDB's join with 16 threads and
47 % less with one. TPC-H query 22 gains 15 %, query 20 only 3 %. `experiments/077-semi-join/`.

## E078 Semi and anti joins that return the build side (2026-12-25): kept

A new operator marks the build rows with a match and returns the rows with or without a mark. TPC-H query 21 takes 15 % less time and query 4 33 %
less, and both are now faster than with DuckDB's join. The 22 queries take 15.3 % less time than with DuckDB's join (16 threads, scale factor 10).
Lesson: a comparison of results does not show that the new code ran; the test must also check the plan. `experiments/078-right-semi-anti-join/`.

## E079 Compare all keys of a bucket at once (2026-12-26): kept

GCC compares the four keys of a bucket one after the other, so AVX2 instructions now do it at once. Joins on sparse unique keys with one build
column take 24 % less time with one thread and 7 % less with 16. TPC-H does not change, because it hardly runs this code. Lesson: work of the processor
between two cache misses is not free, even if the probe waits for main memory most of the time. `experiments/079-simd-bucket-compare/`.

## E080 Pack several key columns with simpler loops (2026-12-26): kept

The loop that packs key columns wrote one flag per row as a byte. A pointer to bytes may refer to any object, so GCC could not use SIMD. With flags of 64 bits and
a separate loop for plain columns it does. The function takes about a quarter of its time, query 9 8 % less with one thread and 4 % less with 16.
Lesson: the type of a small helper array can decide whether the whole loop uses SIMD. `experiments/080-key-packing/`.

## E081 Aggregation on dense keys (2026-12-26): kept as an option, off by default

Not a join, but the same idea as the dense table: the key is the position in an array, and all threads add to the same arrays with atomic operations. Query 18
takes 60 % less time with 16 threads and 72 % less with one, query 13 27 % less. The 22 queries take 13.1 % less time with 16 threads and 17.5 % less with one. The
setting `unchained_aggregate` switches it on, so that the results of the joins stay comparable. Lesson: the profile of whole queries led to a larger gain
outside of the join than any change of the join itself could still bring. `experiments/081-dense-aggregation/`.

## E083 Mark neighbouring keys with one atomic operation (2026-12-26): rejected

The build of the dense table sets one bit per tuple with an atomic operation. Collecting the bits of neighbouring keys saves most of these operations for
sorted keys, but no join gets faster. Lesson: a share in the profile says where the time goes and not why; the atomic operations were only the visible part.
`experiments/083-mark-keys-in-runs/`.

## E082 Compile the extension with a recorded profile (2026-12-26): rejected

With counts of the TPC-H queries (`-fprofile-use`), joins like those of the training take 1 to 3 % less time, but joins on sparse unique keys, which the training
hardly contains, up to 35 % more. TPC-H does not change. Lesson: profile-guided optimization makes everything slower that the training forgets, so a library
for arbitrary queries needs a training with every kind of query. `experiments/082-profile-guided/`.

## E084 Aggregation on dense keys with simpler loops (2026-12-26): kept

One loop per kind of column, as in E069 and E080, and the current run in registers. Query 18 takes 9 % less time with one thread and 5 % less with 16, the
aggregations alone 6 to 10 % and 2 to 5 % less. Lesson: this is the third function in which the separation of plain columns, columns with a list of rows and
columns with NULL paid off, so new operators should start with it. `experiments/084-dense-aggregate-loops/`.

## E085 Request the stored build rows before they are read (2026-12-26): rejected

Joins with text columns read a row of the build side per match from a random address. A prefetch for all rows of a chunk changes nothing. Lesson: a prefetch helps only
where the processor cannot see the next addresses early enough by itself; in a short loop over known addresses it can. `experiments/085-prefetch-rows/`.

## E086 Two threads per core (2026-12-26): measured, no change

With 32 instead of 16 threads, DuckDB takes 10 % less time for the 22 TPC-H queries and the extension 5 % less, so its lead falls from 27 to 23 %. Six of ten join
shapes get 2 to 12 % slower with the extension. Lesson: a lead depends on the number of threads, so a comparison should state both. `experiments/086-two-threads-per-core/`.

## E087 Clang instead of GCC (2026-12-26): no switch

The lead over DuckDB in TPC-H does not depend on the compiler (24.7 % with Clang, 25.5 % with GCC). Single shapes do: with one thread, Clang is 8 to 18 % faster for wide
tuples, duplicates and dense keys, and 5 to 12 % slower for sparse keys. Lesson: a second compiler is a cheap way to find loops where the first one does badly.
`experiments/087-clang/`.

## E088 At most one own build thread per core (2026-12-26): kept

The extension built its tables with as many threads as DuckDB has, so 32 on 16 cores. With one per core, shapes with 32 threads take 1 to 13 % less time, and the
lead in TPC-H rises from 22.6 to 24.9 %. Nothing changes with 16 threads. Lesson: a phase that is limited by the memory gets slower from a second thread per core.
`experiments/088-build-threads-per-core/`.

## E089 One check of the capacity per match (2026-12-26): kept

The probe appended every match of a build side with duplicates to several lists with `push_back`. With one check per match, sparse keys with duplicates take 14 %
less time with one thread and 6 % less with 16, dense keys with duplicates 0 to 7 % less. TPC-H does not change (0.998). A first TPC-H run missed the limit of 1 %
(1.014), so a second run with a control decided. Lesson: a limit of 1 % needs a control and enough rounds to resolve 1 %.
`experiments/089-match-lists/`.

## E090 One check of the capacity per chunk in the build (2026-12-26): kept

The build appended keys and tuples row by row. Writing into lists of the right length takes 3 to 5 % off the join of lineitem with orders with one thread and 1 %
with 16. TPC-H does not change. Measured on top of E089. Lesson: a change of the build shows only in joins whose build side is large, so the total of TPC-H cannot
show it. `experiments/090-sink-loops/`.

## E091 Text values in the build tuple (2026-12-26): rejected

A text in the tuple as the two words of its `string_t` removes the read of the row, but makes the tuple 32 instead of 16 bytes. `sparse_text` takes 26 % more time
with one thread and 5 % more with 16, TPC-H does not change (1.0055). Lesson: with sparse keys, a wider tuple costs more than one read of a row, so compare the
two before removing the read. `experiments/091-text-values/`.

## E092 Hot loops independent of unrelated code (2026-12-26): rejected

Forcing the loops of the probe into their callers removes the 14 % that an unrelated change moved `sparse_duplicates`, but `dense_orders_three_columns` still moves
by 14 %, and this shape does not differ when it runs alone. So the rule of at most 5 % on all shapes is not met. Lesson: a shape time also depends on what ran
before it in the same process, not only on the compiled code. `experiments/092-stable-loops/`.

## E093 Join shapes in a process of their own (2026-12-26): measured, forced inlining rejected

The time of `dense_orders_three_columns` depends on the earlier shapes because glibc returns the 458 MiB of the collected build tuples to the kernel after the build,
and the next execution faults them in again (117,796 faults and 180 ms of system time alone, 747 and 18 ms after all shapes with `text`). With memory that glibc
keeps, the time falls from 768 to 586 ms. One process per shape removes the dependence on earlier shapes, but the same binary still differs by 7.6 % on one shape, so
its expectation of 3 % is not met. The forced inlining of E092 fails the new rule on that shape (+7.2 %) and is rejected for good. Lesson: compare system time and
page faults before blaming the compiled code, because a large buffer that is freed in every query can make its time depend on the queries before it.
`experiments/093-fresh-process/`.

## E094 Build tuples in blocks on huge pages (2026-12-26): kept

After 1 MiB, each build thread collects its tuples in blocks of one huge page. Page faults of lineitem with orders fall from 117,801 to 1,487 per execution, and the
shape takes 22.5 % less time with one thread (758 to 587 ms); other shapes with large build sides take 5 to 8 % less. With 16 threads it takes 4.5 % more, against
the expectation, for a reason that was not examined. TPC-H 0.982 with one thread and 0.988 with 16. Lesson: a gain measured with one thread can turn into a loss
with all threads, so both belong into the hypothesis and the rule from the start. `experiments/094-block-memory/`.

## E095 Build tuples on huge pages with many threads (2026-12-27): both variants rejected

With 16 threads `dense_orders_three_columns` is slower since E094 because glibc keeps most of the memory of the small blocks from one execution to the next and returns
the blocks of 2 MiB, so that the kernel clears about 458 MiB again. Two variants use small blocks where glibc keeps them (large blocks only with one thread, or only
after 32 MiB per thread). Both miss the time rule and raise the peak memory of TPC-H query 9 by about 16 %, so the source is unchanged. With 32 threads the cost does
not occur. Lesson: the price of fresh memory falls only if less memory is needed or if it is kept, so try smaller build tuples (idea 16).
`experiments/095-pages-many-threads/`.

## E096 Several build values in one 64-bit word (2026-12-27): kept

Two or three integer build columns take as many bits as their column statistics need and share one word, so the tuple takes 16 bytes instead of 32. Only one of the
ten shapes and 4 of 46 TPC-H joins qualify. `dense_orders_three_columns` takes 6 % less time with one thread and 33 % less with 16 (expected 5 to 13 %), its peak
memory falls by 32 %, TPC-H 0.987 with 16 threads. Lessons: statistics read directly from a scan are outdated if the same query changes the table (DuckDB skips its
own propagation then), and a comparison with the expected count of 0 new operators can pass because `EXPLAIN` failed. `experiments/096-packed-build-values/`.

## E097 Key and build values share 128 bits (2026-12-27): stopped after the count, not implemented

The idea was a tuple of 16 bytes where the values that do not fit into the payload word use the upper bits of the key word. The one shape with a wide tuple,
`sparse_three_columns`, has hashed keys of 63 bits and 74 bits of values, and all 4 TPC-H joins with a wide tuple already pack into 64 bits (E096). No join would
change. Packing 4 or more columns would add at most one TPC-H join with 0.5 % of the build rows. Lesson: count the bits of the key, too, before planning around
them. `experiments/097-shared-key-word/`.

## E099 Fewer locked instructions in the dense aggregation (2026-12-27): stopped after the bound

A throwaway with plain additions and writes (4 locked instructions left in `Sink` instead of 39, none in the adding code) makes query 18 only 3.1 % faster with
16 threads (65.0 to 63.0 ms, ranges of 6 rounds overlap), query 13 4.9 % faster and TPC-H 1.012 (0.94 to 1.08; control 0.994). The rule asked for a
median of 5 % on query 18, so no correct design was measured and the source is unchanged; the noise does not exclude a true gain above 5 %. E098 had read 22 % from the samples behind the locked instructions; such samples are not a bound for them.
`experiments/099-aggregate-without-locks/`.

## E100 Cheaper unpacking of packed values (2026-12-27): not kept, one shape 0.02 points over the limit

A loop without a branch that GCC vectorizes, NULL in a second loop only where a column holds NULL, one range check per chunk instead of per value:
`dense_orders_three_columns` -17.8 % with 1 thread and -8.2 % with 16, TPC-H 1.000 and 0.999, memory unchanged, comparisons and sanitizers clean. The fixed rule
allows 2 % loss per shape with 1 thread, and `sparse_text` lost 2.02 %. That shape does not run the changed code, and it is 1.8 % slower with our operators
switched off too, so this looks like code placement (E092). The source is unchanged, the change is in `experiments/100-cheaper-unpacking/raw/e100.patch`.

## E101 Fill level of the bucket table (2026-12-27): no variant kept

Count first: no join of the ten shapes or of TPC-H fails by a long chain, and `sparse_three_columns` uses the bucket table (fill level 0.477, 1.16
buckets per probe), so its time does not come from the fallback. At fill levels from about 69 to 75 % (720,720 to 1,500,000 random keys), the table is
refused, with narrow tuples too. At most 25 % for two-place buckets: `sparse_three_columns` -3 % with one thread, +12 % with 16, peak memory +41 %.
At most 50 % for all: no shape changes. The sizes that are refused run mostly 6 to 22 % faster with it, which the rules did not count; the patch and
its test are in `experiments/101-bucket-fill-level/raw/fill50.patch`. Lesson: shapes whose table is always 48 % full cannot show a fault of the fill
level; a benchmark needs a size near the upper end of a power of two.

## E102 No refusal of unique keys by row count (2026-12-27): both variants rejected

Own build sides of 720,720 to 12,000,000 random keys: the baseline refuses 16 of 40 cases, at most 50 % fill (`fill50`) and a chain limit of 128
(`chain128`) none. `fill50`: refused cases 0.78 and 0.85 (1 and 16 threads), but other cases 1.08 with 16 threads (up to +25 %) and peak memory up to
+37 %. `chain128`: refused cases 0.89 and 0.90, others unchanged, memory +1 %, but 12,000,000 wide rows with one in ten matching is 10 % slower than the
unchained table, above the 3 % of the rule, and `sparse_text` moved by +2.5 % (limit 2 %). Lesson: a lower fill level costs on tables that were fine,
and the unchained table can beat the bucket table when few probe rows match. `experiments/102-bucket-table-refusals/`.

## E103 Chains of 128 buckets for narrow tuples (2026-12-27): rejected

New data, narrow build sides 71.5 to 75 % full: the baseline refuses all 40, the variant none. With all probe rows matching they take 0.72 and 0.76 of
the time (1 and 16 threads); with one in ten matching 2.35 and 2.29 times as long, because an absent key reads 2 to 2.5 buckets where the unchained
table's Bloom filter rejects it. Error of the setup: with `join_order` off, the plan had no filter on the probe scan, so all probe rows reached the
table. Lessons: a fuller bucket table is bad at misses; check that a setting that pins the plan does not remove other parts of it.
`experiments/103-longer-narrow-chains/`.

## E104 Cheaper unpacking over five code layouts (2026-12-27): kept

E100's change, both sources built in five placements of the code (unused padding in front of each file of the extension): `dense_orders_three_columns` -17.5 % with
1 thread and -10.4 % with 16, faster in every layout; no other shape more than 0.32 % slower. `sparse_text`, over the limit in E100 by 0.02 points, is -0.20 % with
1 thread: that loss came from the placement of one binary. `experiments/104-unpacking-code-layouts/`.

## E105 Mark joins (2026-12-27): closed by the count, no code

The six mark joins of TPC-H are in q16, q20 and q22; the two largest of q22 compare a 2-byte string, which our joins cannot take. With integer keys only, a free
join would save about 8 % of q22 with one thread (the rule asked for 10) and about 6 % of q20 and q22 together (5, which would need more than 80 % of DuckDB's
join cycles gone). Not built. New open idea 67: short string keys as integers. `experiments/105-mark-joins-count/`.

## E106 Grouped dense build without shared counters, bound first (2026-12-27): stopped after the bound

A throwaway that counts with plain additions: `dense_duplicates` -1.6 % with 16 threads (control -2.8 %), `dense_skewed` -0.4 %; the rule asked for 8 %. The counting
loop has 6.8 % of the samples and still 5.6 % with plain additions: the cost is the access to the counters, not the lock prefix.
`experiments/106-grouped-build-bound/`.

## E107 Absent keys in the bucket table, count and bound (2026-12-27): go on to a design

Normal plans do send absent keys to the bucket table: DuckDB sends only key ranges to the probe scan for two key columns, computed keys, large
unfiltered build sides and RIGHT_ANTI joins. TPC-H Q20 probes 9.1 M times with 99 % misses and 1.76 buckets per miss. The unchained table is at least
5 % faster in 26 of 32 such cases that the baseline accepts (geometric mean 0.77, but up to 1.20 for large narrow builds with half matching). It is
faster even where a miss reads 1.20 buckets, so a byte per bucket for passed keys (outlook, simulated, not built) saves only part of this. Also found:
large builds are refused at fill 0.55 (wide) and 0.65 (narrow). Source unchanged. `experiments/107-bucket-table-misses/`.

## E108 A filter in front of the bucket table (2026-12-28): no variant qualifies

Misses in the bucket table, 64 cases with two key columns (no filter on the probe scan), the shapes, TPC-H Q9 and Q20. Against the baseline, 1 / 16
threads: a byte per bucket for passed keys takes 0.84 / 0.84 of the time on few matches and fails by one all-match case (1.053, limit 1.05); a 16-bit Bloom
filter per home bucket takes 0.50 / 0.60, but 1.14 / 1.07 where all rows match; the adaptive form of the filter takes 0.50 / 0.60, but 1.04 / 1.01 with 8
cases over 1.05, three of them sparse shapes at +12 to +20 % with 1 thread. Source unchanged. Lesson: the reads behind the first bucket are a large part
of what misses cost, and a filter saves far more; the open problem is its cost for probes that match. `experiments/108-bucket-table-filter/`.

## E109 Prefetching in the dense table (2026-12-28): the end of every run, kept

The probe with duplicate keys already requested the first value of a run; it now also requests the last: `dense_duplicates` -5.6 % and `dense_skewed` -5.2 % with 1
thread over three code layouts, no shape more than 0.8 % slower, TPC-H 0.999 and 1.006. Requesting the values of unique keys gains nothing, although a throwaway
says that the reads of values and stored rows of `dense_three_columns` cost two thirds of its time: the short copy loop already overlaps its misses. `experiments/109-dense-prefetch/`.

## E110 Runs of equal group keys added in one pass (2026-12-28): rejected

Without the list of runs, query 18 takes 0.6 % less time with 1 thread (8 % less with 16), and query 13, which shares the loop, 7.6 % more. The rule asked for 3 %
with 1 thread. The 20 % of the samples in `find_runs` are the reading and comparing of keys, not the writing of the list. `experiments/110-one-pass-runs/`.

## E111 Where the adaptive filter of E108 loses on full matches (2026-12-28): diagnosis, no code

The filter is not the cause. Sparse shapes (+103 ms of 511 to 975, 1 thread): the unfiltered probe loop moved into a helper that takes the output lists by
reference, about 17 more instructions per probe key; by value again, instructions and time are the baseline's. Dense shapes (+29 ms of 258 to 302), which
run no changed code: `emplace_back` is no longer inlined in the join operator. Code layout, cache and TLB misses and the choice of the path explain
nothing; writing the filters in the build costs about 4 ms per 8 million tuples, so building them late would not help. Lesson: compare instruction counts
per case before timing a change of a hot loop or of its translation unit. `experiments/111-filter-cost-diagnosis/`.

## E112 Fresh profile after E109 (2026-12-28): three ideas proposed, none started

Against DuckDB's join: TPC-H 0.712 with 1 thread and 0.722 with 16, shapes 0.422 and 0.596. Proposed: a one-column
bitmap for joins with several key columns (query 9 -6.8 %, query 20 -14 %), the `HAVING` inside the dense aggregation
(query 18 -11.6 %), integers in the tuple beside the row for text (`dense_three_columns` about -28 %). Its two thirds
from E109 are misses on stored rows, not on values. `experiments/112-fresh-profile/`.

## E113 The adaptive filter with both compiler faults repaired (2026-12-28): rejected by one shape

The filtered probe out of line, the unfiltered one as in main, probe keys written by index: the instruction gate and stage 1 pass (few matches 0.50 / 0.60 of
the time with 1 / 16 threads, all match 1.00 / 0.97, `sparse_ten_percent_match` -46 %, TPC-H 0.984 and 0.989), but `sparse_duplicates` is 4.4 % slower with 1
thread in three code layouts (limit 1.5 %). That shape uses the unchained table, not the filter: the same instructions take more cycles, because the compiler
no longer moves the `SEMI` test out of the match loop. A throwaway with the test as a compile-time property gives 0.989 there and keeps the gain, but the same
change makes main 8 % faster, and against that main E113 would still be 7.8 % slower. Source not merged; `bench/micro/extension_bench.cpp` needed a later
adaptation (`15c1b09` on the source branch). Lesson: equal instruction counts do not rule out a loss; a loop whose speed depends on the compiler moving a test
out of it should not contain the test. `experiments/113-filter-repaired/`.

## E114 A filter per key column for joins with several key columns (2026-12-29): rejected, one query 0.7 points over the limit

Idea 68. Queries 9 and 20 take 0.788 and 0.765 of the baseline's time with 1 thread and 0.869 and 0.819 of the control's
with 16; TPC-H total 0.966 and 0.973; no result differs under ASan, UBSan and TSan. Rejected because query 4, which has
no such join, is 1.037 against the control with 16 threads (limit 1.03): a 27 ms query with a 1 ms timer, 1.000 against
the baseline in the judged run; a later 12-round repeat outside the rules gave 1.067 with no more instructions.
Rounds of query 4 vary from 25 to 40 ms even for a copy of the baseline, so the data neither shows nor excludes a 3 % loss.
Lesson: before a ratio limit is set for a short query, check that its spread and the timer can resolve that limit.
`experiments/114-composite-key-filter/`.

## E115 The join type as a compile-time value in the match loops (2026-12-29): rejected by the per-query rule

`sparse_duplicates` -9.1 % with 1 thread over three code layouts (-3.6 % with 16), no other shape above +0.3 / +1.2 %, TPC-H 1.002 and 0.987, results equal
under the sanitizers. Rejected because `tpch4` and `tpch6` with 16 threads stay 3.4 and 3.6 % above the control after 32 rounds (limit 3 %); both equal the
baseline in the median and `tpch6` has no join. The function with the loops needs `noinline` and `flatten`: with `noinline` alone the shape takes 14 % more
than before. Lessons: a mutant showed that the first new test did not reach the semi join loop (DuckDB filtered the build side by the probe's key range); a
per-query limit must be wider than what queries of 13 ms timed in steps of 1 ms can resolve. Source (`f6dace4`) not merged. `experiments/115-compile-time-join-type/`.

## E116 A filter per key column, judged again (2026-12-30): kept

Part A: the query 4 difference that rejected E114 is not reproduced (new against old layouts 0.996, 95 % 0.982 to 1.009,
same plans and filters); single starts of a 30 ms query with 16 threads differ by 4 to 7 %. Part B, on main with E115's
source, with the per-query gate of E117: query 9 -21.6 % and query 20 -23.8 % with 1 thread, -13.1 % and -15.0 % with
16; no query objected to; TPC-H total 0.966 and 0.978; shapes and memory unchanged; no result differs under ASan, UBSan
and TSan. `experiments/116-composite-key-filter-again/`.

## E117 A per-query rule that the measurement resolves, and the compile-time join type judged by it (2026-12-29): kept

The per-query rule of E115 asked for 3 % on queries of 13 ms timed in steps of 1 ms. Now: microseconds, several executions per start, ratios to the baseline
paired by round, a verdict only if the interval's half width is at most half the limit (2 % / 3 %), more rounds until it is, processor cycles for queries
whose time stays noisy, and starts beside foreign computing repeated (our own logins were a main source). About 80 minutes per candidate. On A/A rounds 0.2 %
of drawn evaluations object anywhere, but from the rounds that led to the extended form, not from a fresh run; a slowed probe was caught at 4 % or more with
the first form, smaller losses are not proven to be caught. Under this rule the source of E115 (`f6dace4`, unchanged) is kept: `sparse_duplicates` -8.8 % with 1
thread, -4.3 % with 16, TPC-H 0.997 and 0.992, no query over its limit. `experiments/117-query-gate/`.

## E118 HAVING inside the dense aggregation (2026-12-30): rejected

Query 18 never took the new path: its filter compares `finalize(sum(l_quantity))`, a finalized aggregate state, and only
plain columns moved. The README's claim about query 18 was wrong. Comparisons 472 ok and all nine deliberate faults
noticed, but no gain (0.488 s against 0.500 s, 1 thread, same plan), so the gate was not run.
`experiments/118-having-in-aggregation/`.

## E119 E113's filter on the compile-time join type (2026-12-30): rejected by two cases of stage 1

The loss that rejected E113 is gone: with `f6dace4` the match loops compile to the same code with and without the filter, and `sparse_duplicates` takes 0.995
of the baseline's time. Few matches: geometric mean 0.766 / 0.802 (1 / 16 threads), `sparse_ten_percent_match` 0.54 / 0.67. Rejected because two builds of
15 to 35 ms with 16 threads are over their case limits (1.036 for 1.03, 1.079 for 1.05); in the second the byte-identical copy of the baseline was itself at
1.038, so the rule could not resolve it. Lesson, again: check that a per-case limit is wider than the copy's spread before using it.
`experiments/119-bucket-filter-again/`.

## E121 HAVING on a finalized state (2026-12-30): stopped at the bound

The condition on `finalize(state)` moves into the dense aggregation in query 18, and `having.txt` passes (68 ok). Bound
with 1 thread at SF10: 0.491 s to 0.466 s, 5.1 % faster, where more than 8 % was asked for; no rules, layouts or gate.
E112's throwaway gave 11.6 %; why is E122. `experiments/121-having-on-states/`.


## E120 E113's filter judged by a rule that the measurement resolves (2026-12-30): kept

E119's source, unchanged, in a new trial with rules fixed before its measurement; the verdict of E119 stands. All 88 queries of E113's stage 1 by the per-query
gate with E113's limits, judged by time, rounds from an A/A pilot (cap with 16 threads raised from 400 to 1000 after the pilot, before any candidate was
timed). Few matches: geometric mean 0.768 / 0.805 (1 / 16 threads), all others 0.994 / 0.978, no query over its limit; the two cases that rejected E119 are
at -0.6 % (406 rounds) and -1.1 % (68). `sparse_ten_percent_match` -46 / -32 %; TPC-H total 1.0014 / 1.0017, no gain there. Lesson: four rounds could not
resolve probes of 15 to 40 ms with 16 threads, one of them needs some 400. `experiments/120-bucket-filter-judged/`.

## E122 HAVING conditions word by word (2026-12-30): kept

The gap to E112's throwaway was the generic test per group. Conditions are now applied to the 64 groups of a bitmap word
at a time, and query 18 at SF10 takes 14.9 % less time with 1 thread and 3.4 to 5.2 % less with 16 (three layouts). No
objection of the per-query gate, TPC-H total 0.990 / 0.992. `experiments/122-having-gap/`.

## E123 Integers beside the stored text, bound (2026-12-31): worth an implementation

A throwaway that keeps the integer build columns in the tuple beside a row number takes 25 / 26 % less time for
`dense_three_columns` with 1 / 16 threads. Seven TPC-H queries with such joins stay within -1.0 and +0.6 % with 1
thread; with 16 threads they are not resolved. The implementation is E125. `experiments/123-integers-beside-text/`.

## E124 Fresh comparison with DuckDB after E115 to E122, and a profile (2026-12-31): diagnosis, no code

TPC-H SF10 total 0.706 with 1 thread and 0.757 with 16, the ten shapes 0.407 and 0.565 (one process per start and
pinned threads, so not comparable with E112 in detail). No query slower with 1 thread; with 16, queries 1, 12, 17 and
19 at 1.007 to 1.015 with intervals that include 1. Query 18 0.239 / 0.444, query 20 0.785 / 0.846. Memory above
DuckDB with 1 / 16 threads: `sparse_three_columns` +21 / +24 %, query 21 +11 / +12 %. Ours is 12 % of TPC-H cycles with 16 threads, 9 % with 1, more
than half of it the dense aggregation. Proposed, bounds by throwaway still open: read a single key column without
`PackedKeys` (at most about 10 % of query 21) and additions without `lock` for one thread (idea 62 again).
`experiments/124-fresh-comparison/`.

## E125 integers in the tuple beside a stored text (2026-12-31): kept

A build side with integers and a text column kept everything in DuckDB's row. The integers now stay packed in the tuple
beside a row number (segment and place), if a table scan bounds the build rows. `dense_three_columns` takes 23 to 25 %
less time (three layouts, 1 and 16 threads). Only this shape takes the path, no TPC-H query does: a build side behind a
join has no bound. No objection of the per-query gate, TPC-H total 0.999 / 1.000. `experiments/125-integers-beside-text/`.

## E126 One key column read directly, and plain additions with one thread, bounds (2026-12-31): both worth an implementation

Throwaways. A: the right semi and anti join reads a single probe key column into its probe tuples without
`PackedKeys`; query 21 0.961 with 1 thread (0.956 to 0.966) and 0.957 with 16 (the copy at 0.981). B: the dense
aggregation adds plainly, under a mutex per chunk, if the database runs 1 thread; query 18 0.967, query 13 0.968 with 1
thread, unchanged with 16. No other query or shape of the bounds is slower. The one-key patch prepared in E124 did not
remove the copy, and its plain-adds patch was wrong with several threads; neither was used as it was.
`experiments/126-one-key-and-plain-adds/`.

## E127 One key column read directly, and plain additions with one thread (2026-12-31): both kept

The right semi and anti join reads a probe key column without NULL into its probe tuples without `PackedKeys`, and the
dense aggregation adds plainly under a mutex if the scheduler has 1 thread. With 1 thread query 21 takes 5.0 % less time,
query 18 3.6 % less and query 13 3.3 % less at SF10 (three layouts). No objection of the per-query gate, TPC-H total
0.989 / 1.001, peak memory at most +0.8 %. `experiments/127-one-key-and-plain-adds/`.

## E128 TPC-DS SF10, ours against DuckDB (2027-01-01): diagnosis, no code

First measurement on TPC-DS. Results equal in all 99 queries (query 39 differs in the last digits of a floating-point
column, as DuckDB does against itself). 492 of 613 joins run in our operators. Total 0.957 with 1 thread and 0.902 with
16; 13 and 7 queries are slower, worst query 99 (1.92 / 1.60). Most losses have one cause: DuckDB's perfect hash join
returns dictionary vectors and our join copies the texts (idea 80). Our functions take 3.4 % of the time with 1
thread. `experiments/128-tpcds/`.

## E129 Build columns as dictionary vectors, count and bound (2027-01-01): NO-GO by the rule, narrowly

Throwaways for idea 80. The cause that E128 suspected is proven: with text columns as global dictionaries, queries 99,
62 and 22 go from 1.91, 1.55 and 1.31 of DuckDB to 1.05, 1.02 and 1.00 with 1 thread. Without a small row limit large
text build sides lose (`tpcds81` +19 % with 1 thread; up to +35 % with 16), and all columns as dictionaries (B) is
worse than text only (A). Filling costs about 10 ns per build row and text column, single-threaded. With at most 2^17
build rows and a probe estimate of 8 times the build rows (fitted to these data) the large losses go, but `tpcds20`
(1 thread), `tpcds76` and `tpch2` (16) stay 3 to 4 % slower. Next: implement with a parallel fill and gate it.
`experiments/129-dictionary-output/`.
