# E101: which fill level should the bucket table have? (idea 25)

Status: no variant kept; the source is unchanged. The question, the count, the expectations and the rules were written before the first time
measurement.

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

## Results (server, 2026-12-27, `raw/results/`)

Shapes: isolated script, 6 rounds, rotated. Times are medians of `packed4` in ms, the other columns the change against it. `chain128` was not measured
on the shapes and TPC-H, because no join there has a chain of more than 26 buckets.

| Shape | 1 thread: `packed4` | control | fill25 | fill50 | 16 threads: `packed4` | control | fill25 | fill50 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| sparse_one_column | 511.0 | +0.0 % | +0.2 % | +0.2 % | 88.5 | +1.7 % | +0.0 % | +0.6 % |
| sparse_one_null | 520.0 | +0.0 % | +0.1 % | +0.2 % | 90.0 | +2.2 % | +0.0 % | +1.1 % |
| sparse_three_columns | 1083.0 | -0.1 % | **-3.0 %** | +0.1 % | 147.0 | +0.0 % | **+12.2 %** | +0.7 % |
| sparse_text | 979.5 | -0.1 % | -0.3 % | +0.0 % | 157.0 | +0.0 % | +0.6 % | +0.3 % |
| sparse_ten_percent_match | 650.0 | +0.0 % | +0.0 % | +0.2 % | 100.0 | +0.0 % | -1.0 % | -1.0 % |
| sparse_duplicates | 416.0 | -0.2 % | +0.0 % | +0.2 % | 71.0 | -2.8 % | -2.8 % | -1.4 % |
| dense_duplicates | 304.0 | -1.2 % | -0.7 % | -0.8 % | 46.0 | -2.2 % | -2.2 % | -2.2 % |
| dense_skewed | 259.5 | +0.0 % | -0.6 % | -0.2 % | 43.0 | -7.0 % | -7.0 % | -3.5 % |
| dense_three_columns | 1243.5 | -0.4 % | -0.4 % | -0.3 % | 125.0 | +0.0 % | -0.8 % | +0.4 % |
| dense_orders_three_columns | 550.0 | +0.2 % | -0.2 % | -0.3 % | 69.0 | -4.3 % | -2.9 % | -2.2 % |

| TPC-H ratio to `packed4`, median (rounds) | control | fill25 | fill50 |
|---|---|---|---|
| 16 threads, 16 rounds (valid) | 0.9916 (0.921 to 1.114) | 0.9808 (0.917 to 1.086) | 0.9837 (0.892 to 1.056) |
| 1 thread, 4 rounds | 0.9993 (0.994 to 1.016) | 1.0013 (0.998 to 1.008) | 0.9964 (0.992 to 1.000) |

| Peak memory, median of 5, 16 threads | `packed4` | control | fill25 | fill50 |
|---|---:|---:|---:|---:|
| sparse_three_columns | 1247 MiB | +0.4 % | **+41.4 %** | +0.3 % |
| dense_orders_three_columns | 685 MiB | +0.0 % | +0.1 % | +0.1 % |
| TPC-H query 9 | 1267 MiB | -0.1 % | -0.1 % | -0.0 % |

## Verdict

| Rule | fill25 | fill50 |
|---|---|---|
| (a) `sparse_three_columns` gains 5 % and loses with neither thread count | fails: -3.0 %, +12.2 % | fails: +0.1 %, +0.7 % |
| (b), (c) no other shape loses | holds | holds |
| (d) TPC-H at most 1.01 | holds | holds |
| (e) peak memory | fails: +41 % | holds |
| (f) comparisons and sanitizers | not run, the variant is not kept | not run, the variant is not kept |

**No variant is kept; the source is unchanged.** `fill25` reads fewer buckets per probe, but clears and writes 512 MiB more. With one thread that
costs about as much as the probe gains; with 16 threads it costs 18 ms of 147. Why the cost is larger with 16 threads was not measured (E096 saw the
same direction for less memory). As for why `sparse_three_columns` takes twice as long as `sparse_one_column`: it is not the fallback to the unchained
table, and its chains are short.

## The clue, without a rule

Time of the query in ms (median of 4 processes with 5 executions each), build sides of the first rows of `build`, probe side 32 million rows.
`packed4` refuses these (except 720,720 narrow rows with 1 thread) and builds the unchained table.

| Build rows, columns, threads | `packed4` | control | fill25 | fill50 | chain128 |
|---|---:|---:|---:|---:|---:|
| 720,720, one, 1 | 175.0 | 172.0 | 172.5 | 177.0 | 171.0 |
| 720,720, three, 1 | 235.0 | 232.0 | 231.0 | 221.0 | 216.0 |
| 720,720, one, 16 | 20.0 | 21.0 | 20.0 | 22.0 | 20.0 |
| 720,720, three, 16 | 32.0 | 31.0 | 32.0 | 27.5 | 26.0 |
| 786,000, one, 1 | 206.0 | 199.0 | 201.5 | 181.0 | 177.5 |
| 786,000, three, 1 | 245.5 | 242.0 | 238.0 | 229.0 | 228.0 |
| 786,000, one, 16 | 24.5 | 24.0 | 25.0 | 21.0 | 20.0 |
| 786,000, three, 16 | 32.0 | 33.0 | 33.0 | 28.0 | 26.0 |
| 1,500,000, one, 1 | 295.0 | 292.0 | 294.0 | 230.0 | 232.0 |
| 1,500,000, three, 1 | 374.5 | 373.0 | 336.0 | 320.0 | 358.0 |
| 1,500,000, one, 16 | 38.0 | 37.0 | 35.5 | 32.0 | 32.0 |
| 1,500,000, three, 16 | 47.0 | 51.0 | 50.0 | 45.0 | 49.0 |

Where the baseline refuses, a bucket table is mostly 6 to 22 % faster than the unchained table (`fill50`, `chain128`). This is a fault of the bucket
table that the shapes do not show, because their fill level is 0.477. The rules of this experiment do not count it, so it is not a reason to keep a
variant here. A follow-up with a shape of such a size and its own rules could keep the patch.

The measured script wrote 0 into the column `repetition` of `clue.csv`; the rows are in the order of execution, six per process, and were renumbered
with `raw/renumber.py`. The first execution of each process is not counted.

## Kept patch

`raw/fill50.patch`: at most half of the places are used, with a unit test that builds 720,720, 786,000 and 1,048,575 unique random keys in both
tuple widths and refuses a truly duplicate key. It is the simplest change that lets all these builds succeed: with `chain128`, the estimate above
still exceeds the limit near 2^30 tuples at a fill level of 75 %. Its own limit remains: with two places at exactly 50 % and near 2^30 tuples, the
estimated longest chain is 40, more than 32.

## Checks of the patch

On the server, with a copy of the project and `raw/fill50.patch` (`raw/patch-checks.txt`): the daily gate passes (includes, format, debug build with the
address and undefined-behaviour sanitizers, 156 of 156 tests). With the unchanged table, the new test fails in both tuple widths. The thread sanitizer
and the comparisons with DuckDB were not run, because the patch is not committed to the source.
