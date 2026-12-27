# E108: a small filter in front of the bucket table

Status: stage 1 (choose a variant). The variants, the cases, the rules and the expectations were committed before the first time measurement.

## Question

E107 found joins in which most probe keys are not in the bucket table and no filter runs on the probe scan; the unchained table, which rejects such keys
from its directory, was faster there. Can a small array next to the buckets close this gap without slowing down probes that match?

## Variants

Both are patches against the current source (`raw/overflow.patch`, `raw/filter.patch`). Neither changes the chain limit or the fill level.

- **A `overflow`**: one byte per bucket that records which of 8 hash classes did not fit into it (Boost `unordered_flat_map`, see E107). Read only if a
  bucket is full. It saves the reads behind the first bucket, never the first one.
- **B `filter`**: one 16-bit Bloom filter per bucket over the keys whose search *starts* there, tested before the bucket is touched. A probe step prefetches
  the filters of 64 keys, tests them without branches, and prefetches and searches only the keys that pass. The build writes the filters of the buckets of
  its own partition only.
- **C `adaptive`**: B, but each probing thread decides from the share of misses in its last chunks whether to test the filter. Built only if B's cases with
  0 to 50 % matching have a geometric mean below 1 and its cases with 100 % matching one above 1.01 (beyond the control's difference). Its cases then run in
  a second series with the baseline, the control and B, under the same rules.

### Bits per key and hash bits for B

A filter holds the keys of its home bucket, on average places times fill level: 1.9 to 3 for tuples of 16 bytes and 1 to 1.5 for tuples of 32 bytes.
False-positive rates (`raw/false_positives.py`, `raw/false_positives.txt`):

| tuples | fill | 2 distinct bits of 16 | 3 | 4 (the tags of the unchained directory) | 3 positions from hash bits, with repetition |
|---|---|---|---|---|---|
| 16 bytes | 0.48 | 5.6 % | 4.8 % | 5.4 % | 5.4 % |
| 16 bytes | 0.65 | 8.8 % | 8.5 % | 10.0 % | 9.0 % |
| 32 bytes | 0.48 | 1.9 % | 1.3 % | 1.3 % | 1.7 % |
| 32 bytes | 0.65 | 3.0 % | 2.3 % | 2.4 % | 2.7 % |

The unchained directory, with 0.44 to 0.89 keys per slot, has 0.3 to 1.1 %. Three distinct bits are best, but the 4-bit tags of the directory lose only
0.0 to 1.5 percentage points, take one table load and one shift, and exist (`bloom_tag.h`), so B uses them. They come from hash bits 21 to 31; the bucket
index uses the highest bits.

## Cases (stage 1)

Own data (`raw/common.sh`, `raw/data.sh`, a hash offset not used before). All joins have two key columns, so that DuckDB sends only the key ranges to the
probe scan and all 32 million probe rows reach the table with its default optimizers. Build sides of tuples of 16 bytes (one value column) and of 32 bytes
(three), in 16 MiB and 256 MiB of buckets, at fill levels of 0.48 and of 0.60 (narrow) or 0.52 (wide); 0, 10, 50 and 100 % of the probe rows matching; 1
and 16 threads: 64 cases. A build with counters runs every case, and every build side 5 more times with each thread count (`raw/case-count.txt`): all must
build the bucket table. Every binary must return DuckDB's result for every case (`raw/check.txt`). Variants A and B pass `make daily` before any timing.

In addition the ten join shapes, each in a process of its own, and TPC-H Q9 and Q20.

Binaries: `packed4` (baseline), `e108-control` (the same source, built now), `e108-overflow`, `e108-filter` and `e108-unchained` (the unchained table
wherever the baseline builds the bucket table; a reference only). 4 rounds, the order of the binaries rotated, each round under the build lock.

## Rules (fixed before the first measurement)

Time of a synthetic case: median of the 20 counted executions of 4 rounds (6 per process under `EXPLAIN (ANALYZE, FORMAT JSON)`, the first not counted). Time
of a shape or a TPC-H query: median over the rounds of the median of the counted executions. A ratio is a time divided by the baseline's.

Group (a), few matches: the synthetic cases with 0, 10 and 50 % matching, `sparse_ten_percent_match`, TPC-H Q9 and Q20 (they match 25 %, 5 % and 1 % of the
probe rows). Group (b), all match: the synthetic cases with 100 % and the other nine shapes (the dense and the duplicate shapes use no bucket table).

A variant qualifies if

- (a) group (a): geometric mean at most 0.90 with 1 thread and with 16 threads, no case more than 3 % slower, or more than the control differs on it;
- (b) group (b): geometric mean at most 1.02 with each thread count, no case more than 5 % slower, with the same exception;
- (c) peak memory (median of 3 processes) at most +4 % in every synthetic case.

The winner is the qualifying variant with the lowest geometric mean over all cases of (a) and (b) together; within 2 % the simpler one (A before B before C).
No rule is changed or repeated after the measurement. If a variant wins, stage 2 confirms it with 3 code layouts, the ten shapes and TPC-H.

## Expected (before the measurement)

| against `packed4` | A `overflow` | B `filter` |
|---|---|---|
| synthetic, 0 and 10 % matching, fill 0.48 | 0.93 to 0.99 | 256 MiB: 0.55 to 0.75; 16 MiB: 0.65 to 0.90 |
| synthetic, 0 and 10 % matching, higher fill | 0.85 to 0.95 | 0.45 to 0.75 |
| synthetic, 50 % matching | 0.96 to 1.00 | 0.80 to 1.00 |
| synthetic, 100 % matching | 0.99 to 1.02 | 1.02 to 1.12 |
| group (a), geometric mean | 0.93 to 0.98: fails (a) | 0.70 to 0.85 |
| group (b), geometric mean | 1.00 to 1.01 | 1.02 to 1.06: may fail (b), and then C is built |
| peak memory | at most +1 % | at most +2 % |

**What would refute the guess that the filter must come before the bucket:** A passes (a), or A's geometric mean in group (a) is within 0.02 of B's. Then
the reads behind the first bucket, not the first one, are what misses cost. B not beating the baseline by 10 % on misses in the 256 MiB cases would refute
it from the other side: then skipping the bucket saves little, because the steps already overlap the cache misses.
