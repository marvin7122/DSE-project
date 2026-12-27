# E098: where is time still lost? Bounds for the open ideas, without a change of the source

Status: question, method and expectations written before the first measurement.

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
