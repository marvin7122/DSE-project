# E109: prefetching in the dense table (idea 20)

Status: in progress. The reading of the code, the method and the rules were written before the first timing.

## What is prefetched today

`src/dense_key_table.h`, as called from `duckdb_extension/src/physical_unchained_join.cpp`. L2 of the build server: 1 MiB per core; L3: 32 MiB per group of 8 cores.

| Probe path | Used by | Bitmap blocks | Range of positions | Values | Stored build rows |
|---|---|---|---|---|---|
| `find_present_keys` + `find_unique_matches` (unique keys, semi join) | `dense_three_columns`, `dense_orders_three_columns` | not prefetched; not read at all without gaps | none | **not prefetched** | - |
| `for_each_match_batched` (duplicate keys) | `dense_duplicates`, `dense_skewed` | not prefetched | prefetched | prefetched (first line of the run) | - |
| wide tuples (32 bytes) | several build values | as above, the path does not depend on the tuple size | | | |
| row store (`row_storage.cpp`, DuckDB's `Gather`) | `dense_three_columns` (text column) | - | - | - | not prefetched; E085 tried it: no effect |

`TECHNIQUES.md` said that the probe of the dense table has no prefetch. That is wrong for the path with duplicate keys.

Sizes in the four shapes (scale factor 10):

- `dense_three_columns`: 2 M build keys without gaps, so no bitmap read; values 16 MB, probed in random order; rows larger than the L3 cache.
- `dense_orders_three_columns`: the probe side is stored in the order of the build keys, so bitmap, values and rows are read in order.
- `dense_duplicates`, `dense_skewed`: 1 M different keys, bitmap 250 KB (fits into L2); range ends 4 MB and values 64 MB, both prefetched.

So the one unprefetched random access of the table in these shapes is `values[rank]` of the unique path.

## Method

1. Samples (`perf`, user-space cycles) of the four dense shapes with 1 and 16 threads: where the time goes. They are no bound (E098, E099).
2. Throwaway `small`, never committed as source: the values are read at `rank & 4095` instead of `rank` (in the path with duplicates the run starts at
   `position & 4095`). The instructions stay, every value read hits the L1 cache, the results are wrong. It also makes the stored rows of `dense_three_columns` the
   same few rows, so it bounds values and rows together. It does not cover: bitmap blocks and range ends, a sparse bitmap larger than L2 with random probes (none
   of the four shapes has one), and the cost of a prefetch itself.
3. Binaries `packed5` (`main` with E104), a copy of it as control, and `small`; four dense shapes, 1 and 16 threads, 4 rounds, order rotated, 1 execution to warm up
   and 15 timed ones per process; the value of a round is the mean of the executions, of a binary the median of the rounds.

## Rules (fixed before the first timing)

- If `small` gains less than 5 % on every dense shape with both thread counts, no prefetch can reach the rule below and the idea is closed.
- Otherwise at most two variants of prefetching the values (per chunk; only for a table larger than the L2 cache). A variant is kept if: one of the four dense
  shapes is at least 5 % faster with 1 or 16 threads and beyond the control's spread; none of the ten shapes is more than 1.5 % (1 thread) or 3 % (16 threads)
  slower, as the median over 3 code layouts of old and new; TPC-H is at most 1.01 with both thread counts; the checks are clean. The variant is chosen with the
  plain layout first, then only the winner is confirmed over the layouts.
