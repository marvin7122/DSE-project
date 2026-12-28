# E108: a small filter in front of the bucket table

Status: not kept; the source is unchanged. **No variant qualifies in stage 1**, so there is no stage 2. The variants, the cases, the rules and the
expectations were committed before the first time measurement; C's before its own first timing.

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

## Stage 1, first series: neither A nor B qualifies

`raw/results/`, `raw/result.txt` (`raw/analyze.py raw/results`). The control is 1.000 to 1.012 in the four geometric means. All 320 results match DuckDB, all
build sides were accepted in every counted run.

| | group (a), 1 / 16 threads (limit 0.90) | cases over 1.03 | group (b), 1 / 16 threads (limit 1.02) | cases over 1.05 | peak memory, largest |
|---|---|---|---|---|---|
| A `overflow` | 0.844 / 0.836 | 0 | 1.019 / 1.007 | 1 | +1.0 % |
| B `filter` | 0.503 / 0.601 | 0 | 1.137 / 1.065 | 12 / 11 | +1.5 % |
| unchained (reference) | 0.653 / 0.761 | 0 / 2 | 1.307 / 1.273 | 12 / 12 | +3.9 % |

- **A fails (b) by one case:** 16 MiB wide build at 0.48 with all rows matching, 16 threads, 1.053 against a limit of 1.05 (control 1.012). Everything else
  of A holds.
- **B fails (b):** where every probe row matches, the filter costs 4 to 28 %.
- **The guess that the filter must come before the bucket is refuted in the form written above:** A passes (a). The reads behind the first bucket are a
  large part of what misses cost: A takes 0.58 to 1.00 of the baseline's time on group (a), far better than the 0.93 to 0.98 expected. Skipping the first
  bucket too is still worth much more (B 0.23 to 0.96).

## C `adaptive` (written before its first timing)

`raw/adaptive.patch`: the build of B; each probing thread takes the path of B only if at least one key in eight of its last chunk had no match, else the path
of the baseline. The share of misses is known after either path, so no re-check is needed. The limit comes from the first series: the filter cost 4 to 28 %
with all rows matching and saved 13 to 48 % with half of them matching. The state is one value in the probe state of the thread
(`AdaptiveFilterChoice`).

Second series: the same cases, shapes, queries and rules with `packed4`, `e108-control`, `e108-filter` and `e108-adaptive`. C qualifies by (a) to (c) as
above; if it does not, no variant qualifies.

Expected: group (a) within 0.02 of B's geometric means (0.50 and 0.60), since all its cases have at least half misses; group (b) 0.99 to 1.02 with each
thread count. The limit of 5 % per case in group (b) is the risk: A missed it by 0.3 %, and C's build writes the filters that its matching probes then do
not read.

## Stage 1, second series: C does not qualify

`raw/results-second/`, `raw/result-second.txt` (`raw/analyze.py raw/results-second "e108-filter e108-adaptive"`). The series ran later, in a block of its
own, so C and B are compared only with the baseline and the control of this block; nothing is pooled with the first series. All 4 rounds of cases, shapes
and queries and all 3 memory rounds are complete (6,144 and 768 rows); the geometric mean of a binary over the cases differs by at most 1.1 % between the
rounds. All 256 results match DuckDB, and C passes the daily gate.

| rule | limit | control | B `filter` | C `adaptive` |
|---|---|---|---|---|
| (a) geometric mean, 1 / 16 threads | 0.90 | 1.000 / 1.005 | 0.503 / 0.606 | 0.501 / 0.601 |
| (a) cases over 1.03, 1 / 16 threads | 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| (b) geometric mean, 1 / 16 threads | 1.02 | 1.001 / 1.015 | 1.137 / 1.071 | **1.039** / 1.008 |
| (b) cases over 1.05, 1 / 16 threads | 0 | 0 / 0 | 12 / 11 | **5 / 3** |
| (c) largest peak memory ratio | 1.04 | 1.005 | 1.015 | 1.011 |

C's cases over the limit in (b): `sparse_one_column` 1.199, `sparse_one_null` 1.195, `sparse_text` 1.118 (1 thread); `dense_duplicates` 1.093 and 1.067,
`dense_skewed` 1.113 and 1.074 (1 and 16 threads); 16 MiB narrow build at 0.48 with all rows matching 1.072 (16 threads). On the synthetic cases with all
rows matching C is otherwise 0.96 to 1.01. The dense shapes use no bucket table, so their times cannot come from the changed probe; where the sparse
shapes lose their time was not examined.

Expected against measured: group (a) as B, yes (0.501 and 0.601); group (b) 0.99 to 1.02, no with 1 thread (1.039).

No further variant is built from these numbers.
