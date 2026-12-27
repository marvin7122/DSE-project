# E098: where is time still lost? Bounds for the open ideas, without a change of the source

Status: measured. The question, the method and the expectations were written before the first measurement.

## Question

The profile in `TECHNIQUES.md` is from E081, and E084 to E096 changed a lot. Where does the time go now, what is the largest possible gain of every
open idea, and which three experiments come next?

## Method

Binary `bin/packed4` (E096, the current source; the later lint fix touches planning only). It has symbols, so no profile build. Server, scale factor 10,
all scripts hold the build lock. No source change.

- Part 1a: a sampling profile (Linux `perf`) of the 22 TPC-H queries, both settings on, one process per query with 8 executions (as in E078), with 16 threads
  and with one. Events: cycles, fills from DRAM, data TLB misses that also miss the second level. Shares are summed periods over all queries, classes by
  function name (`raw/classify.py`). The classifier was fitted to the published classes and is applied to the raw data of E081 as well; it gives the published
  table within 0.7 points.
- Part 1b: the same for each of the ten shapes, each in its own process, with 1 and 16 threads; classes scan, collect, build, probe, above the join,
  kernel.
- Part 1c, 1d: times with both settings off and on (16 threads and one), and one `EXPLAIN ANALYZE` in JSON per query with one thread for the time and rows
  of every operator. The profiler does not time `Finalize`, so our share from it is a lower bound.
- Part 2a: the binary uses two allocators: DuckDB's own allocator is the bundled jemalloc (`ENABLE_JEMALLOC=ON`), `malloc` and `new` go to glibc
  (`OVERRIDE_NEW_DELETE=OFF`). Variants by environment only: plain, `DUCKDB_JE_MALLOC_CONF=thp:always`, `GLIBC_TUNABLES=glibc.malloc.hugetlb=1`, both.
  `AnonHugePages` of the process is read while it runs. 6 rounds, the order rotated: TPC-H and shapes with 16 threads for all four, shapes with one thread
  for plain and both (3 repetitions). Peak memory with `/usr/bin/time`.
- Part 2b: `taskset`: 8 threads on the cores 0-7 (one L3), 8 threads on 0-3 and 8-11 (4 + 4), 16 threads without `taskset`. Shapes and TPC-H, 6 rounds,
  rotated.
- Part 3: for every open idea the largest possible gain from these numbers, or the reason why it cannot be computed.

## Expectations (written before the measurement)

| Part of the CPU time, TPC-H, 16 threads | E081 | expected |
|---|---|---|
| Scan and decompression | 25.6 % | 27 % |
| Kernel | 16.1 % | 14 % (E094) |
| Our joins and aggregation | 14.8 % | 14 % (E084 to E090) |
| Filters that joins send to the scans | 6.3 % | 6 % |
| DuckDB's row format and hashing | 3.8 % | 4 % |
| DuckDB's aggregation | 2.6 % | 3 % |
| DuckDB's joins | 1.0 % | 1 % |
| Other | 29.8 % | 31 % |

- One thread: less kernel (about 10 %), more scan (about 29 %), our part about the same.
- Shapes, 16 threads: probe is the largest class for the sparse shapes (30 to 50 %), build 15 to 30 %, the kernel 10 to 20 %.
- Against DuckDB alone about -26 % on TPC-H with 16 threads (E084 measured -26.4 %); queries 1 and 6 gain nothing (no join, no dense key).
- DuckDB still computes mark joins and joins that return the probe side in queries 16, 20 and 22; together at most 1 % of the CPU time.
- Part 2a: huge pages for both allocators: TPC-H with 16 threads 0 to 4 % faster, shapes with 16 threads 2 to 8 % faster, peak memory up to 10 % higher.
- Part 2b: 4 + 4 threads and 8 threads on one L3 differ by less than 10 % on most shapes, with the split faster where the tables are large (more cache);
  16 threads stay fastest.

## Results (server, 2026-12-27, `raw/results/`)

The measurements ran one after the other under the build lock (`raw/driver.sh`), and no other process above 20 % CPU was seen at the check points.
`raw/results/profile.txt` holds all class and function tables, `times.txt` the times and operators, `annotate.txt` the hottest instructions.

Deviations from the method: the shapes with one thread in part 2a use 3 repetitions; `raw/q9tlb.sh` was added after the profile. Kernel addresses are hidden, so
the kernel is one class. The samples include process start and the first read of the file (8 executions per process).

### Part 1a: classes, TPC-H, both settings on

E081 is the published table; `raw/classify.py` gives 25.3, 16.1, 14.8, 6.2, 3.4, 2.7, 1.0 and 30.5 % on its raw data.

| Part of the CPU time | E081, 16 threads | now, 16 threads | now, 1 thread | now: DRAM fills / TLB misses, 16 threads |
|---|---:|---:|---:|---:|
| Scan and decompression | 25.6 % | 24.9 % | 28.3 % | 28 / 19 % |
| Kernel | 16.1 % | 14.7 % | 10.0 % | 39 / 22 % |
| Our joins and aggregation | 14.8 % | 14.2 % | 12.6 % | 9 / 4 % |
| Filters that joins send to the scans | 6.3 % | 6.3 % | 7.2 % | 1 / 1 % |
| DuckDB's row format and hashing | 3.8 % | 3.0 % | 2.3 % | 10 / 20 % |
| DuckDB's aggregation | 2.6 % | 2.5 % | 2.7 % | 1 / 1 % |
| DuckDB's joins | 1.0 % | 1.0 % | 1.1 % | 1 / 1 % |
| Other | 29.8 % | 33.3 % | 35.8 % | 13 / 32 % |

Our 14.2 % (12.6 % with one thread): dense aggregation 6.6 (4.6), probe 4.8 (5.8), collect 1.4 (1.3), build 1.3 (0.8).

### Part 1b: shapes, % of cycles

| Shape | ms 16 / 1 threads | 16 threads: scan, collect, build, probe, above, kernel, other | 1 thread: scan, collect, build, probe, above, kernel, other |
|---|---|---|---|
| sparse_one_column | 88 / 511 | 3, 3, 25, 47, 3, 17, 2 | 8, 2, 6, 64, 4, 10, 5 |
| sparse_one_null | 91 / 520 | 4, 5, 24, 46, 2, 16, 4 | 8, 3, 6, 63, 3, 10, 7 |
| sparse_three_columns | 149 / 1083 | 4, 6, 24, 45, 2, 17, 2 | 7, 5, 12, 62, 2, 8, 4 |
| sparse_text | 157 / 973 | 2, 2, 14, 30, 6, 10, 36 (row gather) | 5, 1, 3, 36, 8, 10, 37 |
| sparse_ten_percent_match | 99 / 650 | 2, 3, 22, 55, 2, 14, 2 | 3, 2, 5, 75, 4, 8, 3 |
| sparse_duplicates | 70 / 416 | 4, 1, 20, 49, 4, 15, 7 | 7, 1, 5, 68, 4, 6, 9 |
| dense_duplicates | 45 / 303 | 7, 2, 34, 34, 6, 8, 9 | 10, 2, 10, 56, 9, 5, 8 |
| dense_skewed | 41 / 258 | 7, 2, 38, 28, 6, 10, 9 | 11, 2, 12, 49, 11, 6, 9 |
| dense_three_columns | 126 / 1237 | 8, 0, 1, 22, 2, 4, 63 (row gather) | 11, 0, 0, 22, 0, 3, 64 |
| dense_orders_three_columns | 68 / 550 | 17, 16, 19, 11, 5, 17, 15 | 25, 2, 4, 16, 7, 9, 37 (unpacking) |

### Part 1: our functions with at least 2 % of a shape or 1 % of TPC-H, and what they wait for

| Function | Share of the cycles | Waits for |
|---|---|---|
| `PhysicalDenseAggregate::Sink` | TPC-H 4.6 % (1 thread 2.2), query 18 34 % | locked instructions: 65 % of its samples follow `lock xadd` and `lock or`; 0.6 % of all DRAM fills |
| `ExecuteInternal` (bucket probe inlined) | TPC-H 2.8 % (3.8), sparse_duplicates 49 % (68) | the line of the bucket or of the duplicates: L2, L3, DRAM (71 % of the fills of sparse_duplicates) |
| `find_runs` | TPC-H 1.0 % (1.3) | work: it writes one entry per run into a vector that the next loop reads |
| `PhysicalDenseAggregate::GetDataInternal` | TPC-H 1.0 % (1.0) | the arrays from memory (2.2 % of all DRAM fills) |
| `find_unique_matches`, bucket table | sparse shapes 46-55 % (63-75) | the bucket line from DRAM (70-85 % of the fills); compare and compaction are small |
| `collect_ranges_in_parallel` | sparse shapes 6-14 %, 1 thread 2 % | writing: a second copy of every tuple with streaming stores and a cursor in memory; 2 % of the DRAM fills |
| `build_partition` | sparse shapes 10-18 % (4-10) | the bucket that the tuple goes into (L2/L3) |
| `build_slot_range` | sparse_duplicates 13 % | the directory entry (count and place) |
| `place_grouped_values`, 2 loops | dense_duplicates 28 %, dense_skewed 31 % (1 thread 7-10) | 16 threads: `lock xadd` on a counter that threads share (60 % of the first loop); 1 thread: DRAM |
| `for_each_match_batched` | dense_duplicates 33 % (53), dense_skewed 26 % (46) | the build values of the match from memory (36 % of the fills) |
| `mark_present_keys` | dense shapes 5-8 % | the bitmap of the table (it tests before `fetch_or`) |
| `find_unique_matches`, dense table | dense_three 22 % (21), dense_orders 11 % (16) | rank and value lookup; few DRAM fills with sorted keys |
| `read_packed_values` | dense_orders 11.5 % (17) | work: a `std::optional` per row, kept on the stack, and a branch per value |
| `write_packed_values` | dense_orders 4 % (6) | work per row |
| `place_unique_values` | dense_orders 11 % | loading the collected tuples |
| `Sink` of the join, `mark_nulls` | 2-3 % of the sparse shapes and dense_orders | copying into the collected blocks (dense_orders: 25 % of the DRAM fills) |

`PackedKeys::add_column` (0.8 % of TPC-H, 5 % of query 21) is below the limit and already a plain loop.

### Part 1c: every TPC-H query

Times in ms. "Ours" is the share of the query in our operators: from the operator profile with one thread (without `Finalize`, a lower bound) and from the samples
with 16 threads (only our own functions).

| Query | 16 threads: off, on, on/off | 1 thread: off, on, on/off | ours: profile 1 thread / samples 16 | why we gain little (only where on/off is above 0.9 with one thread) |
|---|---|---|---|---|
| 1 | 43, 44, 1.02 | 616, 619, 1.00 | 0 / 0 % | no join; 4 groups, DuckDB's perfect hash aggregation |
| 2 | 12, 11, 0.92 | 40, 34, 0.85 | 9 / 0 % | |
| 3 | 46, 32, 0.70 | 346, 263, 0.76 | 12 / 6 % | |
| 4 | 40, 28, 0.70 | 299, 274, 0.92 | 9 / 4 % | with one thread the scans dominate |
| 5 | 43, 32, 0.74 | 344, 277, 0.81 | 20 / 7 % | |
| 6 | 13, 13, 1.00 | 173, 171, 0.99 | 0 / 0 % | no join |
| 7 | 43, 36, 0.84 | 358, 321, 0.90 | 13 / 3 % | |
| 8 | 42, 31, 0.74 | 326, 283, 0.87 | 8 / 2 % | |
| 9 | 171, 95, 0.56 | 1624, 830, 0.51 | 47 / 35 % | |
| 10 | 98, 74, 0.76 | 700, 626, 0.89 | 24 / 2 % | |
| 11 | 8, 7, 0.88 | 52, 52, 1.00 | 3 / 1 % | small joins; DuckDB's aggregation and a nested loop join |
| 12 | 35, 32, 0.91 | 365, 358, 0.98 | 2 / 1 % | one small join; scan and filters |
| 13 | 121, 86, 0.71 | 1133, 821, 0.73 | 10 / 19 % | |
| 14 | 37, 29, 0.78 | 347, 280, 0.81 | 25 / 4 % | |
| 15 | 23, 19, 0.83 | 191, 178, 0.93 | 7 / 7 % | scan |
| 16 | 51, 44, 0.86 | 223, 195, 0.87 | 7 / 2 % | |
| 17 | 31, 30, 0.97 | 317, 302, 0.95 | 4 / 1 % | the join filter of the scan is 28 % of the query; the joins see 61'385 rows |
| 18 | 165, 61, 0.37 | 1948, 493, 0.25 | 68 / 55 % | |
| 19 | 26, 27, 1.04 | 264, 264, 1.00 | 0 / 0 % | the join condition is an OR over both sides: DuckDB's join, on 1'134 result rows |
| 20 | 35, 33, 0.94 | 362, 367, 1.01 | 29 / 14 % | a mark join of 8 million rows stays with DuckDB |
| 21 | 88, 76, 0.86 | 930, 728, 0.78 | 31 / 25 % | |
| 22 | 29, 28, 0.97 | 225, 204, 0.91 | 3 / 4 % | three mark joins, 100 of 183 ms operator time |
| all | 1200, 868, 0.72 | 11183, 7940, 0.71 | | |

No query is slower beyond the 1 ms of the timer with 16 threads.

### Part 1d: what DuckDB still computes (one thread, operator profile; all operators 7'650 ms)

| Joins | rows in (probe / build) | ms |
|---|---|---:|
| q22: three mark joins | 1.5 M / 7, 1.36 M / 7, 191 k / 1.9 M | 40.8, 37.3, 22.4 |
| q13: left join | 1.5 M / 1.0 M | 30.3 |
| q20: mark join, inner join | 8.0 M / 21'551, 86 k / 59 k | 29.1, 2.5 |
| q16: two mark joins | 1.86 M / 8, 1.19 M / 56 | 7.4, 5.2 |
| q7 (inner), q22 (nested loop) | 117 k / 120 k, 420 k / 1 | 7.6, 4.6 |
| q2, q11 (nested loop), q15, q17, q19 | below 62 k | 0.3 to 1.7 |
| all joins | | 186 (2.4 %) |

Aggregations: q1 perfect hash 59 M rows into 4 groups 258 ms; hash aggregation q10 1.15 M rows 92 ms, q16 74.5 ms, q9 3.3 M rows 42 ms, q11 10.5 ms, the rest
below 6 ms; ungrouped 6 ms.

### Part 2a: huge pages for all of DuckDB's memory

The bundled jemalloc is built without THP support (`<jemalloc>: No THP support: thp:always`), so no environment variable reaches DuckDB's buffers. The variant
`shim` advises every anonymous mapping of at least 2 MiB (`raw/hugeshim.c`); it raises `AnonHugePages` of query 9 from 444 to 1512 MiB, the glibc tunable by
almost nothing. Ratios to plain, medians of 6 paired rounds:

| | shim | glibc | both |
|---|---|---|---|
| TPC-H, 16 threads | 0.989 (0.93-1.04) | 0.999 (0.91-1.10) | 1.003 (0.96-1.05) |
| sparse shapes, 16 threads | 0.99-1.00 | 1.02-1.07 (slower) | 1.01-1.05 (slower) |
| dense shapes, 16 threads | 1.00-1.02 | 1.00-1.02 | 0.98-1.00 |
| shapes, 1 thread | - | - | 0.977-1.005 |
| peak memory: q9, q18, sparse_three, dense_orders | +13, +24, +5, +6 % | 0 to +5 % | +14, +23, +10, +9 % |

Huge pages beyond the ones of our tables gain nothing here and cost memory. A loaded extension could not reach even the measured level: it cannot switch jemalloc's
pages, only advise memory that it allocates itself, which it already does. Idea 45 is ruled out.

One more check, added after the profile (`raw/q9tlb.sh`): with one thread 55 % of the TLB misses of TPC-H query 9 are in our probe, and glibc's huge pages remove
them (53 M to 9 M sampled misses in total), but the query gains only 1.4 % (826 to 815 ms). Our tables below the mmap threshold lie on small pages; not worth a change.

### Part 2b: the two L3 caches

Ratios to 8 threads as 4 + 4, medians of 6 rounds:

| | 8 threads on one L3 | 16 threads, no `taskset` |
|---|---|---|
| TPC-H | 0.918 (0.88-1.01) | 0.61 |
| dense_duplicates, dense_skewed | 0.73, 0.69 (noisy: up to 1.7 and 1.0) | 0.53, 0.51 |
| other shapes | 0.95-1.02 | 0.68-0.81 |

Sharing data between the two L3 caches costs more than the second cache and its path to memory give. The largest possible gain of placement is about 8 % of TPC-H
and 30 % of the two dense shapes with many rows per key; with 16 threads both caches must be used, so it is a loose bound. 16 threads stay far ahead.

### Against the expectations

Classes: as expected within 1 point, except "Other" (33 instead of 31 %). Against DuckDB alone -28 % with 16 threads, -29 % with one (expected -26 %). Mark joins
stay as expected, but a left join (q13) and queries 2, 7, 11, 15, 17, 19 have DuckDB joins too; together 2.4 % of the operator time, not at most 1 %. Huge pages
were expected to gain and do not. The L3 expectation was wrong: one L3 is faster or equal, not slower.

### Part 3 and the next experiments

The bounds of all open ideas are in `../../TECHNIQUES.md`. Recommended next, each against a copy of the baseline with the rounds rotated, comparisons with DuckDB
and sanitizers clean:

1. E099, dense aggregation with fewer locked instructions (idea 62). First a throwaway with plain additions, which gives the exact bound. Keep the real variant if
   query 18 gains at least 5 % with 16 threads (6 rounds), no shape and neither query 13 nor 15 loses more than 2 % (or the control's difference), TPC-H with 16
   threads is at most 1.00 and the peak memory of query 18 rises by at most 10 %.
2. E100, mark joins (idea 5). First count the rows and the duplicates of the six joins; lists of 7 or 8 values may not profit from a table. Keep if query 22 with
   one thread gains at least 10 %, or queries 20 and 22 together 5 %, TPC-H is at most 1.00 and no shape loses more than 2 %.
3. E101, grouped build of the dense table without shared counters (idea 63). Keep if `dense_duplicates` or `dense_skewed` with 16 threads gains at least 8 %, the
   other loses at most 3 %, with one thread both lose at most 2 %, and the peak memory rises by at most 5 %.
