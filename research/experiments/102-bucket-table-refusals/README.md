# E102: the bucket table must not refuse unique keys because of the row count

Status: count done; question, expectations and rules written before the first time measurement.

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
