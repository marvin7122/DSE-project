# E119: E113's filter in front of the bucket table, on top of the compile-time join type

**Verdict: rejected by rule in stage 1.** With 16 threads one case with few matches and one other case are over their case limits (1.036 and 1.079 of the
baseline); every other rule of stage 1 holds, and stage 2 was not run. In the second case a byte-identical copy of the baseline was itself at 1.038, so the
rule could not resolve that case against its limit of 1.05. The source (branch `exp/e119-bucket-filter-again`) is not merged. The question, expectations and
rules below were committed before the first time measurement.

## Question

E113's filter made joins with few matches much faster (`sparse_ten_percent_match` -46 % with 1 thread, -33 % with 16; TPC-H 0.984 and 0.989) and was
rejected because `sparse_duplicates`, which does not use the filter, was 4.4 % slower with 1 thread: the compiler no longer moved the test of the join type
out of the match loop of the unchained table. E115 removed that test (`f6dace4`, kept by E117). Does E113's filter pass on top of it?

## Change

E113's source (tip `15c1b09` of its source branch) on `main` with `f6dace4`, the filter unchanged. One conflict, in the join operator: E113's writing of the
probe keys by index now sits in `probe_chunk` in front of the calls of `list_matches`.

## Gate before timing: the loss of E113 is gone

1 thread, user space, the candidate against `main` with `f6dace4`, mean of 3 runs (`raw/step2.sh`, `raw/counts.log`):

| shape | instructions | cycles |
|---|---|---|
| `sparse_duplicates` | 0.970 | 0.981 |
| `dense_duplicates` | 0.976 | 0.983 |
| `dense_skewed` | 0.975 | 0.976 |
| `sparse_ten_percent_match` | 0.881 | 0.584 |

The machine code of the six `list_matches` functions is the same with and without the filter, addresses aside (`raw/step2.log`): the filter no longer changes
how the match loops are compiled. Cycles are one-process counts, not a measurement of time.

## Rules

Baseline: `main` with `f6dace4`; if E116 is kept, `main` with `f6dace4` and E116, and the candidate is built on the same. All data is measured afresh; nothing
of E113 enters the verdict.

**Stage 1**, E113's required gain, unchanged (`raw/stage1.sh`, `raw/analyze.py`): the 64 cases with two key columns, the ten shapes and TPC-H Q9 and Q20 with
1 and 16 threads, 4 rounds of baseline, its copy and candidate in rotating order, the median of the rounds.

- (a) cases with 0 to 50 % matching (`sparse_ten_percent_match`, Q9 and Q20 among them): geometric mean at most 0.90 with both thread counts, no case more
  than 3 % slower, or than the copy differs from the baseline.
- (b) all other cases: geometric mean at most 1.02, no case more than 5 % slower, with the same exception.
- (c) peak memory at most +4 % in every case (3 processes).

**Stage 2**, only if stage 1 passes (`raw/stage2.sh`): three code layouts of baseline and candidate (E104), measured as in E117.

1. No shape more than 1.5 % (1 thread) or 3 % (16 threads) slower: the median of the candidate's layouts against the median of the baseline's, each layout the
   trimmed mean of its paired ratios to the baseline's first layout; 12 rounds with 1 thread, 30 with 16.
2. `sparse_ten_percent_match` not slower at all, by the same measure.
3. Every TPC-H query passes the per-query gate at both thread counts (`research/PROTOCOL.md`; plan of E117, extra rounds by its rule).
4. TPC-H total at most 1.005 with both thread counts: per layout the median over the complete rounds of the ratio of the summed times, then the median of the
   layouts.

The limits of the gate hold here too (E117): no independent fresh A/A run of its extended form, and losses between its limit and 4 % are not proven to be
caught. Its plan was made from A/A runs of an earlier `main`.

**Stage 3**, correctness: the daily gate and lint; `raw/checks.sh`, the comparisons with DuckDB under ASan and UBSan with assertions with 0 failures, TSan
with 0 reports and a control that does report, and a mutant whose filtered search finds nothing, which the comparisons must report. If they do not, the
comparisons do not reach the filter, and a test that does is added first.

All hold: the change is kept. Otherwise it is rejected. No rule or verdict changes after the timing.

## Expected

- Stage 1 (a): 0.50 with 1 thread and 0.60 with 16, within 0.03, as E113. (b): 0.97 to 1.00. (c): at most +1.6 %.
- Shapes: `sparse_ten_percent_match` -40 to -46 % (1 thread); `sparse_duplicates` and the dense duplicate shapes 0 to 3 % faster; `sparse_one_column` and
  `sparse_one_null` about 1 % faster.
- TPC-H total 0.98 to 0.99; no query over its limit.
- **Most likely to fail:** one case of (b) with 16 threads among the 16 MiB builds, or one short TPC-H query with 16 threads.

## Amendment before the timing: the baseline includes E116

E116 was kept after the rules above were committed. Before the first timing, only the baseline changes:

- Baseline: `main` with `f6dace4` and E116's two commits (`dd28a71`, `841cb21`), in the three code layouts that E116 measured (`e116-f1`, `e116-f2`,
  `e116-f3`; their source copy equals this base in all 83 files of `src/` and `duckdb_extension/`). They take the place of `e115-final`, `e115-new2` and
  `e115-new3`, and `e116-f1` is the baseline of stage 1 with its copy as control. The candidate is E113's source on the same base, layouts `e119-r1` to `r3`.
- Every rule, limit and the gate's plan stay as they are.

Before the timing (`raw/prepare.sh`, `raw/prepare.log`):

- The mutant whose filtered search finds nothing fails 11 comparisons with DuckDB (joins with several key columns), so the comparisons reach the filtered
  search and no test was added. The candidate passes all 410.
- Instructions and cycles of the gate before timing, on the new base: `sparse_duplicates` 0.968 and 0.996, `dense_duplicates` 0.974 and 1.013,
  `dense_skewed` 0.974 and 0.975, `sparse_ten_percent_match` 0.881 and 0.587 (`raw/counts-rebased.log`).

## Stage 1: failed

`raw/stage1.sh`, `raw/results/`, `raw/result-stage1.txt`; 4 rounds and 3 memory rounds complete (4,608 and 576 rows), all 128 checked results match DuckDB.

| rule | limit | copy of the baseline | candidate |
|---|---|---|---|
| (a) geometric mean, 1 / 16 threads | 0.90 | 1.001 / 0.984 | 0.766 / 0.802 |
| (a) cases over 1.03 | 0 | 0 / 0 | 0 / **1** |
| (b) geometric mean, 1 / 16 threads | 1.02 | 0.999 / 1.005 | 0.991 / 0.987 |
| (b) cases over 1.05 | 0 | 0 / 0 | 0 / **1** |
| (c) largest peak memory ratio | 1.04 | 1.004 | 1.013 |

The two cases, both with 16 threads; ratios to the baseline and the medians of the four rounds in ms:

| case | candidate | copy | baseline rounds | candidate rounds |
|---|---|---|---|---|
| narrow, 2^18 buckets, 629,145 rows, no match (a, limit 1.03) | 1.036 | 0.976 | 15.6 16.3 17.5 16.7 | 16.0 17.8 18.7 15.2 |
| wide, 2^18 buckets, 251,658 rows, all match (b, limit 1.05) | 1.079 | **1.038** | 31.6 34.2 31.9 33.6 | 34.9 33.1 36.1 37.4 |

Both are probes of a few tens of milliseconds whose rounds overlap. In the second, the byte-identical copy of the baseline was 3.8 % slower than the
baseline, so a limit of 5 % could not be resolved there. That explains the rejection; it does not overturn it: the rules judge the measured values, and no
rule changes after the timing.

`sparse_ten_percent_match` takes 0.540 / 0.670 of the baseline's time (1 / 16 threads), `sparse_duplicates`, which failed E113, 0.995 / 0.992, TPC-H Q9
0.995 / 0.976 and Q20 0.995 / 0.952.

Against the expectations: (a) was expected at 0.50 / 0.60 and is 0.766 / 0.802; (b) 0.991 / 0.987 and memory 1.3 % are as expected. The expected failure was a
case of (b) with 16 threads among the 16 MiB builds, and one of the two is that.

## Correctness

The mutant fails 11 of the comparisons and the candidate passes all 410 (`raw/prepare.log`). The daily gate passed. `extension_bench.cpp` compiles against the
system's Google Benchmark; the server cannot download the version that CodSpeed uses. The runs under ASan, UBSan and TSan (`raw/checks.sh`) were stopped
when the change was rejected, during their first build, so there is no result.

## Verdict

Rules (a) and (b) of stage 1 each have one case over its limit: the change is rejected.

