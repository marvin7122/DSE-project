# E103: chains of 128 buckets for buckets with four places

Status: not kept; the source is unchanged. The question, the count, the expectations and the rules were written before the first time measurement.

## Question

E102 rejected a limit of 128 buckets for all tuple widths, but its narrow cases that the baseline refuses all got faster. That pattern was seen after
the measurement, so it is tested again here on new data, and the cases of E102 do not count. The variant `narrow128` allows a chain of 128 buckets if a
bucket has four places and keeps 32 for two places; nothing else changes. Are build sides of narrow tuples then never refused, do they get faster, and
does nothing else change?

## Cases

Own data (`raw/common.sh`, `raw/count.sh`): unique random keys from another hash than in E101 and E102. Build sides of 786,000, 3,050,000, 6,200,000,
12,500,000 and 24,000,000 rows (71.5 to 75 % full) and of 1,000,000 and 8,000,000 rows (48 %, never refused), with one value column or three small ones
that pack into one word (both 16 bytes per tuple); a probe side of 32 million rows of which all or one in ten match; 1 and 16 threads: 56 cases. Two
more cases are wide (32 bytes per tuple, three columns of 40 bits): 12,500,000 rows, one in ten matching, which the variant must leave unchanged.

In all cases the optimizers `join_order` and `build_side_probe_side` of DuckDB are off, so that the table that the query writes on the right is the
build side. Without this, DuckDB built the 24 million packed rows on the probe side.

Binaries: `packed4` (baseline), `e103-control` (the unchanged source, built now with the same toolchain) and `e103-narrow128`.

## Count

Instrumented builds of the current source and of the variant (`raw/count.txt`, `raw/count-table.txt`).

- All cases build the intended table and use a bucket table or, if refused, the unchained table; none uses the dense table.
- **The baseline refuses all 40 narrow cases with a fill level of 71.5 % or more**, and both wide cases. It builds the 16 narrow cases at 48 %.
- **`narrow128` refuses no narrow case**; the longest chain to a build key is 53 buckets. It refuses the two wide cases as the baseline does.

## Expected (before the measurement)

| | `narrow128` against `packed4` |
|---|---|
| refused narrow cases, geometric mean | 0.75 to 0.95 with both thread counts (E102: 0.71 to 0.96 per case) |
| cases that are not refused, and the wide case | 0.99 to 1.01: the same tables and the same probe code |
| peak memory | at most the baseline's; lower for some large cases |
| ten shapes, TPC-H | unchanged: no join there has a chain above 32 buckets |
| worst case with keys of equal hashes | about 4 times the time of the baseline for an absent key with the same hash (128 instead of 32 buckets) |

## Rules (fixed before the first measurement)

Each case: one process per binary and round runs the query 6 times under `EXPLAIN (ANALYZE, FORMAT JSON)`, whose `total_time` has nanoseconds; the first
one is not counted; 6 rounds, the order of the binaries rotated. The time of a case is the median of the 30 counted executions; a ratio is that time
divided by the baseline's. Each round of all binaries holds the build lock, and it is free between rounds.

- (a) `narrow128` refuses no narrow case; a build side with a real duplicate key is still refused, and so is a set of many different keys with equal
  hashes.
- (b) Narrow cases that the baseline refuses: the geometric mean of the ratio is at most 0.95 with 1 thread and at most 0.95 with 16, and no case is
  more than 3 % slower, or more than the control differs on it.
- (c) Cases that are not refused, and the wide cases: the geometric mean is at most 1.01 with each thread count; no case is more than 3 % (1 thread) or
  5 % (16 threads) slower, with the same exception.
- (d) Peak memory (median of 3 processes): at most +3 % in every case.
- (e) Ten shapes, 6 rounds: at most 2 % slower with 1 thread and 3 % with 16, or at most the control's difference. TPC-H ratio at most 1.01 with 1 thread
  (4 rounds) and with 16 threads (16 rounds, valid if the control is within 0.99 to 1.01, one repeat if not).
- (f) The daily gate, all comparisons with DuckDB, and the address, undefined-behaviour and thread sanitizers are clean.

If a rule fails, the later measurements that cannot change the verdict are not run. If (e) fails only on one shape where the control moved in the same
direction, that is reported and not repeated until it passes.

Reported without a rule: the time of a probe with absent keys next to the largest set of keys with equal hashes that the table still accepts, baseline
against `narrow128` (`raw/worst.cpp`).

## Results (server, 2026-12-27, `raw/results/`, `raw/analysis.txt`)

Times are medians of `packed4` in ms; the other columns are the change against it. An asterisk marks a case that the baseline refuses.

| Build rows | columns | match | 1 thread: ms | control | narrow128 | 16 threads: ms | control | narrow128 | memory, narrow128 (16 threads) |
|---:|---|---|---:|---:|---:|---:|---:|---:|---:|
| 786,000 * | one | all | 361.3 | -0.1 | -29.6 | 33.4 | -0.9 | -29.5 | -1.3 |
| 786,000 * | one | tenth | 199.6 | -2.7 | +150.5 | 21.5 | -1.5 | +89.5 | -1.3 |
| 786,000 * | packed | all | 450.7 | -0.7 | -23.9 | 41.2 | -0.7 | -26.7 | -1.3 |
| 786,000 * | packed | tenth | 211.6 | -3.5 | +143.4 | 23.5 | +0.6 | +83.7 | -1.0 |
| 3,050,000 * | one | all | 806.9 | -0.4 | -39.9 | 89.7 | +1.0 | -33.9 | -3.3 |
| 3,050,000 * | one | tenth | 379.7 | +0.2 | +156.2 | 51.0 | -0.1 | +174.4 | -3.5 |
| 3,050,000 * | packed | all | 895.9 | +0.0 | -35.7 | 94.2 | -1.2 | -34.4 | -3.4 |
| 3,050,000 * | packed | tenth | 398.3 | -0.2 | +149.0 | 52.9 | -0.2 | +166.2 | -3.2 |
| 6,200,000 * | one | all | 924.9 | +0.0 | -29.2 | 123.5 | -0.4 | -21.2 | -5.3 |
| 6,200,000 * | one | tenth | 491.4 | -0.4 | +162.6 | 80.4 | +2.3 | +185.7 | -5.2 |
| 6,200,000 * | packed | all | 1029.3 | +0.2 | -26.1 | 128.4 | +0.2 | -22.0 | -5.4 |
| 6,200,000 * | packed | tenth | 519.5 | -0.0 | +155.2 | 85.2 | -2.6 | +171.5 | -5.4 |
| 12,500,000 * | one | all | 1072.9 | +0.3 | -23.5 | 175.7 | -1.3 | -16.7 | -6.8 |
| 12,500,000 * | one | tenth | 642.6 | +0.2 | +145.7 | 129.2 | +0.3 | +157.5 | -6.5 |
| 12,500,000 * | packed | all | 1194.2 | +0.2 | -21.1 | 179.4 | -0.6 | -15.6 | -6.9 |
| 12,500,000 * | packed | tenth | 688.2 | -0.2 | +136.2 | 130.9 | +0.7 | +154.8 | -8.7 |
| 24,000,000 * | one | all | 1282.2 | +0.1 | -23.7 | 258.7 | -0.2 | -18.5 | -6.7 |
| 24,000,000 * | one | tenth | 865.5 | +0.1 | +88.4 | 213.5 | +0.5 | +73.4 | -7.2 |
| 24,000,000 * | packed | all | 1430.7 | +0.4 | -21.2 | 259.4 | +0.3 | -16.9 | -7.5 |
| 24,000,000 * | packed | tenth | 938.5 | -0.0 | +81.6 | 214.4 | +0.1 | +75.3 | -7.1 |
| 1,000,000 | one | all | 190.8 | -0.8 | -1.1 | 22.9 | +4.3 | +0.7 | -0.1 |
| 1,000,000 | one | tenth | 252.7 | -0.9 | -0.6 | 27.3 | -4.2 | +0.0 | +0.0 |
| 1,000,000 | packed | all | 279.6 | -0.4 | -0.6 | 29.4 | +2.8 | -0.7 | -0.1 |
| 1,000,000 | packed | tenth | 265.9 | -0.4 | -0.1 | 27.6 | +1.4 | +1.9 | +0.2 |
| 8,000,000 | one | all | 521.8 | +0.0 | -0.2 | 87.7 | +0.8 | -0.4 | +0.0 |
| 8,000,000 | one | tenth | 640.6 | +0.2 | -0.2 | 98.8 | -0.2 | -0.2 | +0.1 |
| 8,000,000 | packed | all | 631.6 | +0.1 | -0.3 | 90.9 | +1.0 | +0.9 | +0.0 |
| 8,000,000 | packed | tenth | 674.1 | +0.1 | -0.3 | 99.1 | +1.3 | +0.9 | +0.0 |
| 12,500,000 * | wide | tenth | 893.3 | +0.1 | -0.3 | 167.7 | +0.5 | +1.1 | +0.1 |

| | control | narrow128 | limit |
|---|---:|---:|---:|
| (b) refused narrow cases, geometric mean, 1 thread | 0.997 | **1.304** | 0.95 |
| (b) refused narrow cases, geometric mean, 16 threads | 0.998 | **1.320** | 0.95 |
| (c) not refused and wide, geometric mean, 1 thread | 0.998 | 0.996 | 1.01 |
| (c) not refused and wide, geometric mean, 16 threads | 1.008 | 1.005 | 1.01 |
| (d) peak memory, worst case | +1.5 % | +0.3 % | +3 % |

Split by the match rate, which was not a rule: with all rows matching the refused cases take 0.72 (1 thread) and 0.76 (16 threads) of the baseline's
time, each between 0.60 and 0.84; with one in ten matching they take 2.35 and 2.29 times as long, each between 1.73 and 2.86.

## Why one in ten is slower: all probe rows reach the table

An absent key reads buckets until one has a free place. At 72 to 75 % fill these are 2.2 to 2.7 buckets (`raw/count.txt`, `miss_mean`), and with one
in ten matching `narrow128` read 2.1 to 2.5 buckets per probe. The unchained table rejects most absent keys by the Bloom filter in its directory.

**This is partly an error of the setup.** In all cases of E103 the optimizers `join_order` and `build_side_probe_side` were off. Without `join_order`
the plan also has no filter on the probe scan: all 32 million probe rows reach the table. With the default optimizers, or only with
`build_side_probe_side` off, 3.3 million do (`raw/extra/filter.txt`, 786,000 rows). So the one-in-ten cases measured a join without the filter of the
probe side, unlike E101, E102 and the normal plan of these queries. The cases with all rows matching are not affected in what reaches the table. The
rules were fixed with these cases, so they are not measured again here; how `narrow128` behaves with one in ten matching behind the filter is open.

## Machine code

Of 879 functions of the join and its tables, exactly one differs between `e103-control` and `e103-narrow128`: `build_partition` of the narrow bucket
table. Its disassembly grows from 692 to 728 words (mnemonics and operands; `raw/extra/code.txt` labels them "instructions" by mistake).
`try_build`, the wide `build_partition` and all probe loops are the same (`raw/compare_code.py`,
`raw/extra/code.txt`, which keeps the summary).

## Worst case, without a rule

Narrow tuples, one partition, keys with equal hashes; 3 rounds, one core (`raw/worst.cpp`, `raw/extra/worst.txt`).

| | baseline | narrow128 |
|---|---:|---:|
| largest set of keys with equal hashes that is accepted | 128 | 512 |
| absent key with the same hash, ns per probe | 32 to 35 | 132 |
| other absent keys in the same table, ns per probe | 9 | 33 |

## Verdict

| Rule | Result |
|---|---|
| (a) no narrow refusal; duplicates and equal hashes refused | no narrow refusal (0 of 56, baseline 40); more than 512 equal hashes refused; the duplicate test was not run |
| (b) refused narrow cases | **fails**: 1.30 and 1.32; all 20 cases with one in ten matching are over the limit |
| (c) not refused and wide | holds |
| (d) peak memory | holds: at most +0.3 %; the refused cases need 1 to 9 % less |
| (e) shapes and TPC-H, (f) gate, comparisons, sanitizers | not run, they cannot change the verdict |

**`narrow128` is not kept; the source is unchanged.**
