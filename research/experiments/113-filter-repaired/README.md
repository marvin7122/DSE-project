# E113: the adaptive filter of E108 with the two compiler faults of E111 repaired

**Verdict: rejected by rule in stage 2.** `sparse_duplicates` with 1 thread is 4.4 % slower (limit 1.5 %) in all three code layouts; every other rule
holds. The source (`86fab25`) is not to be merged. After the source commit, `bench/micro/extension_bench.cpp` still called `find_unique_matches` without the
new argument and did not compile in CI (the daily gate does not build the micro suite); the caller was adapted later, in commit `15c1b09` on the source
branch. The rules and expectations below were committed before the first time measurement.

## Change

Variant C of E108: a 16-bit Bloom filter per home bucket of the bucket table, built in the partitioned build, and a choice per thread whether the next probe
tests it (from one key in eight without a match on). E111 found two faults in how it was compiled, both repaired here:

- The loop without a filter takes its output lists by value again (`find_in_every_bucket`).
- The join operator writes the probe keys of a chunk by index, so it has no `std::vector::emplace_back` that the compiler may stop inlining.

The filtered search (`find_behind_filters`) is out of line. Baseline is `packed6` (main, `d70d2b8`), the control is the same source built again.

## Instruction gate

1 thread, one execution per case, user-space instructions against `packed6` (`raw/gate.sh`, `raw/gate/`). Rule: at most +1 % on the seven cases of E111 and
the ten shapes, except where the filter is on; at most three source forms, chosen by these counts only.

| case | form 1 | form 2 | form 3 (kept) | filter writes in form 3, millions |
|---|---|---|---|---|
| `sparse_one_column` | 0.9987 | 0.9993 | 0.9985 | 22 |
| `sparse_one_null` | 0.9984 | 0.9987 | 0.9986 | 22 |
| `sparse_three_columns` | 1.0028 | 1.0028 | 1.0026 | 40 |
| `sparse_text` | 0.9991 | 0.9992 | 0.9992 | 24 |
| `sparse_ten_percent_match` (filter on) | 0.8805 | 0.8955 | 0.8808 | 774 |
| `sparse_duplicates` | **1.0603** | **1.0530** | 0.9880 | 2 |
| `dense_duplicates` | **1.0486** | **1.0433** | 0.9743 | 0 |
| `dense_skewed` | **1.0499** | **1.0438** | 0.9734 | 0 |
| `dense_three_columns` | 1.0000 | 1.0001 | 1.0001 | 0 |
| `dense_orders_three_columns` | 1.0000 | 1.0001 | 0.9999 | 0 |
| 8,053,064 narrow build, all match | 0.9973 | 0.9987 | 0.9930 | 24 |

- Form 1 (by value, filtered search out of line) repairs the sparse cases. `emplace_back` stays out of line in the join operator.
- Form 2 (the filtered search also moved into `bucket_table.cpp`) does not change that: the size of the filtered search is not what decides it.
- Form 3 is form 1 with the keys written by index. It passes. Form 1 is its base and not form 2, because it is the smaller change and executes fewer
  instructions where the filter is on.

The filter writes (the count minus that of the same source without them) are 0.4 to 0.5 % of the sparse cases' instructions.

The committed source differs from form 3 only in the order of two parameters (a clang-tidy finding). Its binary is byte-identical to form 3's (`raw/gate/`,
`final`), which is the one that is timed.

## Rules

Stage 1: cases, groups, rounds and limits of E108 (64 cases with two key columns, the ten shapes, TPC-H Q9 and Q20; 1 and 16 threads; 4 rounds of all
binaries in rotating order, the median of the rounds).

- (a) cases with 0 to 50 % matching (`sparse_ten_percent_match`, Q9 and Q20 among them): geometric mean at most 0.90 with 1 and with 16 threads, no case
  more than 3 % slower, or than the control differs from the baseline.
- (b) all other cases: geometric mean at most 1.02, no case more than 5 % slower, with the same exception.
- (c) peak memory at most +4 % in every case (3 processes).

Stage 2, only if stage 1 passes: 3 code layouts of the old and the new source (E104). No shape more than 1.5 % (1 thread) or 3 % (16 threads) slower;
`sparse_ten_percent_match` not slower at all beyond the control; all of TPC-H at most 1.01 of the baseline's total with both thread counts; daily gate,
lint, the 368 comparisons with DuckDB under ASan and UBSan, TSan with a control. All hold: the change is kept.

## Expected (before the measurement)

- (a): as C in E108, 0.50 with 1 thread and 0.60 with 16, within 0.03.
- (b): geometric mean 0.99 to 1.01 with both thread counts. E108 had 1.039 with 1 thread from the two faults.
- (c): at most +1.5 %.
- **Most likely to fail:** a single case of (b) with 16 threads, one of the 16 MiB builds. They take 20 to 45 ms, E108's control differed there by up to 6 %,
  and C was 7 % slower in one of them. The dense shapes were C's worst cases and now execute 3 % fewer instructions than the baseline.
- In stage 2, `sparse_ten_percent_match` is expected to be faster, and the riskiest rule to be a shape over its limit in one layout.

## Stage 1: passed

`raw/results/`, `raw/result.txt`; 4 rounds and 3 memory rounds complete (4,608 and 576 rows), all 128 checked results match DuckDB.

| rule | limit | control | new |
|---|---|---|---|
| (a) geometric mean, 1 / 16 threads | 0.90 | 0.999 / 0.995 | **0.497 / 0.600** |
| (a) cases over 1.03 | 0 | 0 / 0 | 0 / 0 |
| (b) geometric mean, 1 / 16 threads | 1.02 | 0.999 / 0.978 | **0.999 / 0.966** |
| (b) cases over 1.05 | 0 | 0 / 0 | 0 / 0 |
| (c) largest peak memory ratio | 1.04 | 1.004 | 1.016 |

`sparse_ten_percent_match` 0.538 / 0.660 of the baseline, TPC-H Q9 0.907 / 0.954, Q20 0.861 / 0.887. The largest case of (b) is `sparse_duplicates` with 1
thread, 1.046. As expected, except that the 16 MiB builds, with control values down to 0.85, did not come near the limit.

## Stage 2: details fixed before its timing

`raw/stage2.sh`, `raw/evaluate_stage2.py`, `raw/checks.sh`. 7 binaries for the shapes (the baseline, its copy, 3 layouts of old and of new), 4 rounds per
thread count; per shape and source the median of the three layouts of the medians over the rounds. `sparse_ten_percent_match` may be slower only by as much
as the control is. TPC-H: the 22 queries with the plain builds, 16 rounds with 16 threads and 4 with 1, the ratio of the sums of the per-query medians,
paired by round, median over the rounds.

## Stage 2: failed on one rule

`raw/results-stage2/`, `raw/result-stage2.txt`, `raw/stage2.log`. Change of the median of the three layouts, new against old; the control is the baseline's
copy against the baseline.

| shape | 1 thread | per layout | control | 16 threads | control |
|---|---|---|---|---|---|
| `sparse_one_column` | -0.8 % | -0.6 -0.8 -0.7 | +0.1 | -4.5 % | -0.6 |
| `sparse_one_null` | -1.1 % | -0.8 -1.1 -0.6 | 0.0 | -4.9 % | +0.6 |
| `sparse_three_columns` | 0.0 % | +0.1 -0.0 +0.1 | -0.1 | -3.1 % | +0.7 |
| `sparse_text` | +0.2 % | -0.2 -0.6 +1.4 | +1.2 | -2.5 % | +0.6 |
| `sparse_ten_percent_match` | -46.0 % | -46.0 -46.1 -45.9 | -0.2 | -32.5 % | -0.5 |
| `sparse_duplicates` | **+4.4 %** | +4.2 +4.4 +4.8 | 0.0 | 0.0 % | +1.5 |
| `dense_duplicates` | -1.1 % | -1.1 -0.2 -1.8 | -0.4 | 0.0 % | -1.1 |
| `dense_skewed` | -1.6 % | -1.6 -2.0 -1.0 | -0.2 | -2.5 % | -2.4 |
| `dense_three_columns` | 0.0 % | +0.2 +0.0 +0.3 | +0.1 | 0.0 % | -0.8 |
| `dense_orders_three_columns` | -0.1 % | +0.1 -0.3 -0.2 | +0.2 | +0.8 % | +2.5 |

All of TPC-H: 0.984 of the baseline with 1 thread (control 1.000), 0.989 with 16 (control 1.006). Daily gate (165 tests) and lint passed.

Checks (`raw/sanitizers/`): 368 comparisons under ASan and UBSan with assertions, 0 failures. TSan: 368 ok, 0 reports, the control with a removed lock 20
reports (`raw/checks-tsan.log`). The first TSan run (`raw/checks-first-run.log`, 298 comparisons "differ") is void: `diagnosis.sh` replaced the shared source
copy while the build lock was free, so that binary printed timer lines into the results. `tsan.sh` repeats it from a source copy of its own.

Against the expectations: (a) 0.497 / 0.600 and no shape worse in (b) as expected; (b) with 16 threads 0.966, below the expected 0.99 to 1.01; (c) 1.6 %,
expected at most 1.5 %. The case expected to fail did not. The failing shape was not expected, although stage 1 already showed it at 1.046 (limit 1.05).

## Diagnosis of `sparse_duplicates`, 1 thread

4 million probe keys against 8 million build rows with 999,651 distinct keys (8 rows per key). Data in `raw/results-diagnosis/`; scripts `raw/diagnosis.sh`,
`raw/annotate.sh`, `raw/bound.sh`, `raw/bound_symbols.sh`.

**The filter is not involved.** The keys repeat, so the bucket table refuses the build and the join uses the unchained table. It has no filters of E113, and
`AdaptiveFilterChoice` is never consulted (it changes 0 times; 1,079 of the 4,000,000 keys, 0.03 %, have no match). There are no two paths to force. The build
is not it either (below). The loss is in the compiled probe loop of the unchained table.

Per probe key, from samples of one execution (`per-key.txt`); "probe" is the symbol holding the probe, "rest" all other symbols of the process. In `packed6`
that symbol also holds the inlined remainder of `ExecuteInternal`.

| event | build, old / new | probe, old / new | rest, old / new |
|---|---|---|---|
| cycles | 28.9 / 31.9 | 395.4 / 448.8 | 123.8 / 119.0 |
| instructions | 99.6 / 102.9 | 264.7 / 264.5 | 365.8 / 349.2 |
| L1 data cache load misses | 5.95 / 5.89 | 11.34 / 11.48 | 7.10 / 7.19 |
| last-level cache misses | 0.08 / 0.08 | 7.32 / 7.40 | 1.23 / 1.11 |
| data TLB load misses | 0.00 / 0.00 | 0.00 / 0.01 | 0.05 / 0.09 |

The instruction gate did cover this shape: the whole process executes 0.988 of the baseline's instructions. It could not show the loss, which is more cycles
for the same instructions, with the same cache and TLB misses. Branch mispredictions, op cache against decoder and failed store forwarding do not differ
enough to explain it (`pipeline.csv`).

**What differs in the code** (`match-loops.txt`). The match loop of `for_each_tuple_match_batched` calls `append_match` for every match, and `append_match`
tests `join_type == SEMI`. In `packed6` the compiler moved that test out of the loop. `e113-t1`, main with nothing but the indexed write of the probe keys,
has it inside the loop and is as slow as E113 (1.044). So the change of form 3 that rescued the instruction counts changed how the compiler builds another
loop of the same function. Main with only timers added (`e113-tm-old`) is as slow too (1.044), so the timer builds cannot split build and probe time
(`summary.txt`), and this loop's speed depends on what else is in its function.

**Throwaway bound** (`bound.sh`): the `SEMI` test made a compile-time property of the loop (`std::true_type` / `std::false_type`, chosen once per chunk).
8 rounds, 1 thread, against `packed6`; `x0` is main with only this change, `x1` is E113 with it.

| shape | control | E113 | x0 | x1 |
|---|---|---|---|---|
| `sparse_duplicates` (413 ms) | 1.001 | 1.044 | 0.918 | **0.989** |
| `sparse_ten_percent_match` | 0.999 | 0.540 | 1.002 | 0.541 |
| `dense_duplicates` | 1.002 | 0.988 | 1.000 | 0.982 |
| `dense_skewed` | 1.002 | 0.983 | 1.008 | 0.990 |

So a small change removes the loss against today's main and keeps the gain on few matches. Two limits of this bound:

- The same change makes main itself 8 % faster on this shape (`x0`). Against a main that had it, `x1` is 7.8 % slower (409 against 380 ms) and would fail
  again. In `x0` the probe is inlined into `ExecuteInternal`, in `x1` it is the separate function `probe_chunk` (`bound-symbols.txt`); whether that is the
  remaining difference was not tested.
- Four shapes of one build each, one code layout, no TPC-H, no 16 threads. It is a bound, not a candidate.

A follow-up would therefore take the compile-time test into main first, on its own, and only then measure the filter against that main.
