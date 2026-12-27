# E101: which fill level should the bucket table have? (idea 25)

Status: count done; question, expectations and rules written before the first time measurement.

## Question

A bucket of the bucket table holds two tuples of 32 bytes or four of 16 bytes. At most 75 % of the places are used, the bucket count is a power of two
(so the fill level lies between 37 and 75 %), a full bucket continues in the next one, and a chain longer than 32 buckets makes the build fail; the
extension then builds the unchained table. A benchmark found that `try_build` returns nothing for 720'720 unique random keys with wide tuples. Does this
happen in the shapes or in TPC-H, does it explain that `sparse_three_columns` takes twice as long as `sparse_one_column`, and would a lower fill level help?

## Count

A measurement build of the current source (not committed; `raw/instrument.py` makes it from the source) printed, for every join of the ten shapes and the
22 TPC-H queries (scale factor 10) with 1 and 16 threads, the table that is built, the result of `try_build`, its time, the fill level, the chains of an
insertion without a chain limit, and the buckets read per probe (`raw/count.txt`).

- **No join of the shapes or of TPC-H fails by a long chain**, with 1 and with 16 threads. `try_build` refuses four joins for duplicate keys
  (`sparse_duplicates`, one join each of queries 8, 12 and 18), after 0.0 to 1.7 ms.
- Only `sparse_three_columns` has a wide tuple in a bucket table. No TPC-H join has one (all wide ones pack into 64 bits, E096, or are dense).
- `sparse_three_columns` uses the bucket table. So the fallback does not explain its time.

| Join (16 threads agree with 1 thread) | width | rows | fill | buckets per probe | longest chain (hit, miss) |
|---|---:|---:|---:|---:|---|
| `sparse_one_column`, `_one_null`, `_text` | 16 | 8,000,000 | 0.477 | 1.04 | 12, 13 |
| `sparse_ten_percent_match` | 16 | 8,000,000 | 0.477 | 1.15 | 12, 13 |
| `sparse_three_columns` | 32 | 8,000,000 | 0.477 | 1.16 | 22, 26 |
| TPC-H, all bucket tables that are built | 16 | 624 to 456,771 | 0.39 to 0.66 | 1.02 to 1.76 | at most 17, 19 |

The other dense joins use the dense table. The clue was counted through SQL with build sides of the first rows of the shapes' `build` table
(`raw/count-clue.txt`):

| Build rows | fill | narrow: longest chain, result | wide: longest chain, result |
|---:|---:|---|---|
| 720,720 | 0.687 | 30 (1 thread, ok), 33 (16 threads, refused) | 59, refused |
| 786,000 | 0.750 | 36 to 42, refused | 77 to 83, refused |
| 1,500,000 | 0.715 | 39 to 40, refused | 79 to 80, refused |

The refusal costs 0.2 to 3.8 ms here. So also narrow tuples are refused at a high fill level, not only wide ones.

## Theory

With `b` places per bucket, `m` buckets and fill level `a`, the number of tuples whose home lies in a range of `l` buckets is about Poisson distributed
with mean `abl`. A run of `l` full buckets needs at least `bl` of them, whose probability falls like `exp(-I l)` with `I = b (a - 1 - ln a)` (Chernoff
bound; times a factor of about `l^-1.5`; Knuth, TAOCP vol. 3, section 6.4, analyses linear probing with buckets). The longest of the runs among `m`
buckets is then about the `l` with `I l + 1.5 ln l = ln m`. This is an estimate, not a proof.

| places `b` | fill `a` | tuples | longest chain, estimated | counted |
|---:|---:|---:|---:|---:|
| 2 | 0.477 | 8 million | 26 | 26 |
| 4 | 0.477 | 8 million | 13 | 13 |
| 2 | 0.687 | 720,720 | 57 | 73 |
| 2 | 0.75 | 786,000 | 86 | 93 |
| 2 | 0.50 | 2^30 | 40 | - |
| 4 | 0.50 | 2^30 | 20 | - |
| 4 | 0.75 | 2^30 | 85 | - |

So with a limit of 32 and up to 2^30 tuples, buckets of four places are safe only up to a fill level of about 60 %. Two places need at most 50 %, and
near 2^30 tuples at exactly 50 % the limit is still too small.

## Variants

Baseline `packed4` (the current source) and `control`, a copy of it.

| Variant | Change | Effect on the ten shapes and TPC-H, by the count |
|---|---|---|
| `fill25` | buckets with two places are at most 25 % full | only `sparse_three_columns`: 2^24 instead of 2^23 buckets, 1 GiB instead of 512 MiB |
| `fill50` | all buckets are at most 50 % full | no shape; TPC-H joins with a fill level above 0.5 get twice the buckets (under 320,000 rows each) |
| `chain128` | a chain may have 128 buckets | none; only the clue is timed with it |

## Expected (before the measurement)

| | `fill25` | `fill50` |
|---|---|---|
| `sparse_three_columns`, 1 thread | 1083 ms to 1090-1180 ms (0 to 9 % slower: more memory to clear, 1.04 instead of 1.16 buckets per probe) | unchanged, within 1 % |
| `sparse_three_columns`, 16 threads | 146 ms to 145-160 ms | unchanged, within 2 % |
| other shapes | within 1 % (1 thread), 2 % (16) | the same |
| TPC-H ratio | 0.995 to 1.005 | 0.995 to 1.005 |
| peak memory of `sparse_three_columns` | +20 to +40 % | unchanged |

No variant is expected to reach the required gain. `fill50` and `chain128` cannot reach it, because `sparse_three_columns` builds the same table with them.

## Rules (fixed before the first measurement)

A variant is kept if all hold, compared with `packed4` and `control`, shapes with the isolated script, 6 rounds, rotated:

- (a) With 1 thread or with 16 threads `sparse_three_columns` gains at least 5 %, and it loses with neither.
- (b) No other shape loses more than 2 % with 1 thread, or more than the control differs on it.
- (c) No shape loses more than 3 % with 16 threads, with the same exception.
- (d) The TPC-H ratio is at most 1.01 with 1 thread (4 rounds) and with 16 threads (16 rounds, valid if the control is within 0.99 to 1.01, one repeat
  if not).
- (e) Peak memory: `sparse_three_columns` at most +25 %, `dense_orders_three_columns` and TPC-H query 9 at most +3 %.
- (f) All comparisons with DuckDB, the daily gate of the project and the runs with the address, undefined-behaviour and thread sanitizers are clean.

The simplest variant that holds wins.

In addition, without a rule: the clue (720,720, 786,000 and 1,500,000 build rows with one and three value columns) is timed with `packed4`, `control`
and the three variants, to see what a refusal costs compared with a bucket table.
