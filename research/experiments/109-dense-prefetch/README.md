# E109: prefetching in the dense table (idea 20)

Status: kept (the run-end prefetch). The reading of the code, the method and the rules were written before the first timing.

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

## Bound

`raw/evaluation.txt` (first block), `raw/small.patch`. `small` against `packed5`, control in brackets.

| Shape | 1 thread | 16 threads |
|---|---|---|
| `dense_duplicates` | -23.3 % (-0.7) | -11.6 % (+3.2) |
| `dense_skewed` | -12.3 % (-0.1) | -6.2 % (-1.0) |
| `dense_three_columns` | -66.5 % (-0.3) | -69.7 % (-0.8) |
| `dense_orders_three_columns` | +0.5 % (+0.1) | +3.3 % (+0.6) |

## Variants, plain layout

Two different accesses, one variant each, both only for a value array larger than 1 MiB:

- `group` (`raw/group.patch`), unique keys: request the values of 64 matches before they are read.
- `runend` (`raw/runend.patch`), duplicate keys: also request the line of the last value of every run.

| Shape | 1 thread: `group` | `runend` | control | 16 threads: `group` | `runend` | control |
|---|---|---|---|---|---|---|
| `dense_duplicates` | -0.5 % | -5.6 % | -0.2 % | +1.3 % | -6.5 % | -3.2 % |
| `dense_skewed` | -0.2 % | -5.0 % | -0.1 % | -1.2 % | -0.4 % | +3.2 % |
| `dense_three_columns` | -1.0 % | -0.4 % | -0.4 % | -0.5 % | -0.5 % | -0.6 % |
| `dense_orders_three_columns` | +3.0 % | +0.0 % | -0.1 % | -0.7 % | +1.9 % | -0.3 % |

The values of the unique path are not worth a request: the loop that copies them is short, so the processor already works on many of them at once (as with the
stored rows in E085). `dense_three_columns` keeps its bound for another remedy, fewer or smaller rows. `group` is out, `runend` is confirmed.

## `runend` over three code layouts

`raw/layouts/`, median over the layouts in ms.

| Shape | 1 thread: old / new | change | 16 threads: old / new | change |
|---|---|---|---|---|
| `dense_duplicates` | 301.5 / 284.5 | -5.6 % (3 of 3 layouts faster) | 44.5 / 44.0 | -1.1 % |
| `dense_skewed` | 258.5 / 245.0 | -5.2 % (3 of 3) | 42.5 / 39.5 | -7.1 % |

The other eight shapes change by -0.4 to +0.6 % with 1 thread and by -0.8 to +0.8 % with 16. TPC-H (`raw/tpch/`, 4 rounds): 0.9989 with 1 thread (control 1.0011),
1.0055 with 16 (control 1.0103).

## Checks

Daily gate 156 of 156 tests, `lint` clean. Comparisons with DuckDB with AddressSanitizer, UndefinedBehaviorSanitizer and assertions: 368 ok, 0 failures; with
ThreadSanitizer: 368 ok, 0 reports (the control without the lock gives 35).

## Decision

All rules hold: keep `runend`. The gain is for builds with duplicate keys whose values do not fit into L2. The committed comment names this directory; the measured
source differs from the committed one only in that line.
