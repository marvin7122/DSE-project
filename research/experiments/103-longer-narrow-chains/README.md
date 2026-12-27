# E103: chains of 128 buckets for buckets with four places

Status: count done; question, expectations and rules written before the first time measurement.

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
