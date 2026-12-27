# E102: the bucket table must not refuse unique keys because of the row count

Status: neither variant kept; the source is unchanged. The question, the count, the expectations and the rules were written before the first time
measurement.

## Question

E101 found that `try_build` refuses unique random keys if the row count lets the fill level come near 75 %: a chain then becomes longer than 32 buckets,
and the extension builds the unchained table. The ten shapes cannot show this, because their tables are 48 % full. Does at most 50 % fill (`fill50`)
or a limit of 128 buckets (`chain128`) remove the refusals without making anything slower, and which of the two is better?

## Cases

Own data (`raw/count.sh`): build sides of 720,720, 1,150,000, 1,500,000, 9,200,000 and 12,000,000 unique random keys of 63 bits (fill level of the
baseline 0.69, 0.55, 0.72, 0.55, 0.72), with one value column (tuple of 16 bytes) and three (32 bytes; the values take 40 bits each, so they are not
packed), a probe side of 32 million rows of which all or one in ten match, 1 and 16 threads: 40 cases. The query sums the probe value and the build
columns.

Binaries, no new builds for the times: `packed4` (baseline, the current source), `e101-control` (a copy), `e101-fill50`, `e101-chain128`.

## Count

Instrumented builds of the three sources (`raw/count.txt`, `raw/count-table.txt`).

- Every case uses the bucket table path (not the dense table) with the intended build side. With one in ten matching, DuckDB drops 2 of 9.2 and 12
  million build rows, whose keys lie outside the range of the probe keys, and its scan filter lets about 3.3 million of the 32 million probe rows reach
  the table.
- **The baseline refuses 16 of the 40 cases**: all 8 with 12,000,000 rows, and the 8 with three columns and 720,720 or 1,500,000 rows. It builds the
  others, also the narrow tables that are 69 and 72 % full (longest chain to a build key 22 to 31 of 32): at this fill level a refusal depends on the keys.
- `fill50` and `chain128` refuse none.

| Build rows | columns | baseline: fill, longest chain (hit, miss) | result | fill50: fill, longest chain (hit, miss) |
|---:|---|---|---|---|
| 720,720 | one | 0.687, 23, 29 | built | 0.344, 6, 7 |
| 720,720 | three | 0.687, 46, 56 | refused | 0.344, 10, 14 |
| 1,150,000 | one | 0.548, 12, 18 | built | 0.274, 5, 5 |
| 1,150,000 | three | 0.548, 24, 39 | built | 0.274, 8, 10 |
| 1,500,000 | one | 0.715, 29, 36 | built | 0.358, 5, 8 |
| 1,500,000 | three | 0.715, 57, 77 | refused | 0.358, 10, 15 |
| 9,200,000 | one | 0.548, 16, 19 | built | 0.274, 6, 6 |
| 9,200,000 | three | 0.548, 31, 35 | built | 0.274, 11, 12 |
| 12,000,000 | one | 0.715, 40, 46 | refused | 0.358, 7, 9 |
| 12,000,000 | three | 0.715, 80, 91 | refused | 0.358, 13, 18 |

The table shows 1 thread, all rows matching. "Hit" is the most buckets that the search for a build key reads, "miss" for an absent key; the insertion
fails if a hit would need more than 32. The chains are those of an insertion without limit, and the hit length depends on the order in which the
threads collect the tuples (up to 34 for 1,150,000 wide rows with 16 threads, which the baseline still built).

## Expected (before the measurement)

| | `fill50` | `chain128` |
|---|---|---|
| refused cases, geometric mean of the time ratio | 0.80 to 0.95 | 0.80 to 0.95 |
| cases not refused | 1.00 to 1.05: every table gets twice the buckets; the worst, 9,200,000 wide rows with 16 threads, 5 to 15 % slower (E101, `fill25`) | 1.00: the same tables as the baseline |
| peak memory | above +15 % for 9,200,000 and 12,000,000 rows | at most the baseline's |

So `chain128` is expected to hold and `fill50` to fail on the large tables that the baseline builds.

## Rules (fixed before the first measurement)

Each case: one process per binary and round runs the query 6 times, the first one not counted; 6 rounds, the order of the binaries rotated. The time of
a case is the median of the 30 counted executions; a ratio is that time divided by the baseline's. Runs are strictly one after the other.

- (a) The variant refuses none of the 40 cases.
- (b) Cases that the baseline refuses: the geometric mean of the ratio is at most 0.95 with 1 thread and at most 0.95 with 16, and no case is more than
  3 % slower, or more than the control differs on it.
- (c) Cases that the baseline does not refuse: the geometric mean is at most 1.01 with each thread count; no case is more than 3 % (1 thread) or 5 %
  (16 threads) slower, with the same exception.
- (d) Peak memory (16 threads, median of 5): no case more than 15 % above the baseline.
- (e) Ten shapes and TPC-H: for `fill50` the numbers of E101 count (they hold rules (b) to (d) there). `chain128` builds the same tables there as the
  baseline, because E101 counted no chain above 32 except for duplicate keys, which are refused at the first duplicate; the ten shapes are run with 3
  rounds as a check against rules (b) and (c) of E101.
- (f) Before the source changes for good: the daily gate, all comparisons with DuckDB, and the address, undefined-behaviour and thread sanitizers are
  clean.

If both variants hold, the one whose geometric mean over all 40 cases is at least 2 % lower wins, otherwise the one with less peak memory. If only the
refusals of one tuple width are fixed cleanly, that is reported; no new variant is made after seeing the numbers.

## Results (server, 2026-12-27, `raw/results/`, `raw/analysis.txt`)

Times are medians of `packed4` in ms; the other columns are the change against it. An asterisk marks a case that the baseline refuses.

| Build rows | columns | match | 1 thread: ms | control | fill50 | chain128 | 16 threads: ms | control | fill50 | chain128 | memory: MiB | fill50 | chain128 |
|---:|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 720,720 | one | all | 229 | -0.4 | -21.0 | +0.4 | 25 | +8.0 | +6.0 | +0.0 | 453 | +3.4 | -0.3 |
| 720,720 | one | tenth | 176 | -1.1 | +0.3 | +0.0 | 21 | +14.3 | +9.5 | -2.4 | 453 | +3.7 | +0.0 |
| 720,720 * | three | all | 596 | -0.8 | -36.2 | -26.2 | 58 | +0.0 | -24.1 | -22.4 | 473 | +6.6 | -0.2 |
| 720,720 * | three | tenth | 240 | -1.3 | -6.7 | -7.9 | 32 | +0.0 | -4.7 | -6.2 | 473 | +6.7 | -0.0 |
| 1,150,000 | one | all | 223 | +0.0 | +24.7 | -0.4 | 30 | +3.3 | +23.3 | +3.3 | 479 | +6.8 | +0.1 |
| 1,150,000 | one | tenth | 192 | -1.6 | +1.0 | -0.5 | 26 | +0.0 | +0.0 | +0.0 | 479 | +6.7 | -0.0 |
| 1,150,000 | three | all | 575 | +1.0 | -2.8 | +1.4 | 60 | +5.8 | +5.0 | -0.8 | 516 | +12.3 | -0.1 |
| 1,150,000 | three | tenth | 258 | -1.2 | -1.0 | -0.4 | 35 | -2.9 | +5.7 | -5.7 | 514 | +12.6 | +0.1 |
| 1,500,000 | one | all | 297 | -0.3 | +4.7 | -0.3 | 36 | +1.4 | +20.5 | +2.7 | 489 | +6.5 | +0.0 |
| 1,500,000 | one | tenth | 196 | -1.0 | -2.6 | -0.5 | 28 | +0.0 | -1.8 | -3.6 | 489 | +6.5 | +0.0 |
| 1,500,000 * | three | all | 1014 | +0.1 | -37.5 | -18.2 | 98 | +1.0 | -26.5 | -2.0 | 527 | +12.0 | -0.3 |
| 1,500,000 * | three | tenth | 277 | -1.1 | -7.2 | -1.1 | 42 | -3.6 | -4.8 | -7.1 | 526 | +12.1 | -0.1 |
| 9,200,000 | one | all | 577 | -0.1 | -10.0 | +0.1 | 105 | -1.0 | +1.4 | +1.0 | 822 | +31.3 | +0.0 |
| 9,200,000 | one | tenth | 390 | +0.4 | -0.9 | +1.5 | 92 | +0.0 | +9.2 | -1.1 | 841 | +30.4 | +0.0 |
| 9,200,000 | three | all | 1210 | -0.1 | -7.5 | -0.2 | 166 | -1.5 | +3.9 | -2.7 | 1402 | +36.8 | +0.4 |
| 9,200,000 | three | tenth | 664 | -2.6 | +4.7 | -1.4 | 124 | -1.2 | +16.9 | -0.4 | 1416 | +36.3 | +0.3 |
| 12,000,000 * | one | all | 1074 | -0.1 | -47.4 | -28.7 | 179 | +1.1 | -31.8 | -23.5 | 976 | +20.5 | -6.4 |
| 12,000,000 * | one | tenth | 795 | -0.9 | -11.1 | -4.3 | 154 | +1.3 | -8.8 | -9.4 | 1017 | +19.7 | -6.3 |
| 12,000,000 * | three | all | 1588 | -0.2 | -22.5 | -2.9 | 234 | +0.4 | -17.7 | -0.4 | 1632 | +32.2 | +1.0 |
| 12,000,000 * | three | tenth | 976 | -0.6 | +9.3 | +10.0 | 190 | -1.3 | +1.6 | -7.6 | 1669 | +31.2 | +0.9 |

| | control | fill50 | chain128 |
|---|---:|---:|---:|
| refused cases, geometric mean, 1 thread | 0.994 | 0.780 | 0.892 |
| refused cases, geometric mean, 16 threads | 0.999 | 0.846 | 0.898 |
| other cases, geometric mean, 1 thread | 0.994 | 0.986 | 1.000 |
| other cases, geometric mean, 16 threads | 1.021 | 1.081 | 0.992 |
| all 40 cases | 1.003 | 0.938 | 0.954 |
| peak memory, worst case | +0.4 % | +36.8 % | +1.0 % |

The control differs by up to 14 % on single cases with 16 threads: those take about 21 to 25 ms, and the timer counts whole milliseconds.

Ten shapes with `chain128`, 3 rounds: with 1 thread all are within 1.6 % of `packed4` except `sparse_text`, +2.5 % (control +1.8 %), above the
2 % of rule (b) of E101; `dense_duplicates` is 1.6 % faster (control 2.0 %). With 16 threads none is more than 1.1 % slower. No join there has a chain
above 32 buckets, so the extra time of `sparse_text` cannot come from longer chains; a shifted code layout (E093) is a likely but untested reason.

## Verdict

| Rule | fill50 | chain128 |
|---|---|---|
| (a) no refusal | holds: 0 of 40 (baseline 16) | holds: 0 of 40 |
| (b) refused cases | fails: 12,000,000 wide, one in ten, 1 thread +9.3 % (control -0.6 %) | fails: the same case +10.0 % |
| (c) other cases | fails: 16 threads 1.081; 8 cases over the limit, the worst 1,150,000 narrow +24.7 % | holds: 1.000 and 0.992, no case over the limit |
| (d) peak memory | fails: up to +36.8 % (9,200,000 wide) | holds: at most +1.0 % |
| (e) shapes and TPC-H | holds (E101) | fails narrowly: `sparse_text` +2.5 % with 1 thread |
| (f) gate, comparisons, sanitizers | not run | not run |

**No variant is kept; the source is unchanged.**

By tuple width, without making a new variant of it: with narrow tuples `chain128` removes all refusals (the 4 cases with 12,000,000 rows) and those
cases get 4 to 29 % faster; its failures are with wide tuples. For 12,000,000 wide rows of which one in ten match, the unchained table that the baseline
falls back to is faster than a bucket table with either variant with 1 thread, so a refusal is not always a loss there.

`fill50` was also slower where nothing was refused, for example 25 % on 1,150,000 narrow rows with all rows matching, although it reads fewer buckets
per probe there. Its table is twice as large, which is a likely reason; no hardware counter was read.

## What each variant would leave open

- `fill50`: with two places per bucket at exactly 50 % fill and near 2^30 rows, the estimated longest chain is about 40 (E101), above 32.
- `chain128`: a probe can read up to 128 buckets instead of 32, for example for an absent key next to many keys with equal hashes; such a set is still
  refused from 257 wide or 513 narrow tuples. The estimate of E101, which gives 92 for the 91 counted here, says that wide tuples at 75 % fill exceed 128
  from about 3 * 10^7 rows on; narrow ones stay below it up to 2^30.
