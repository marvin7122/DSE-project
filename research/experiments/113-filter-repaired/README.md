# E113: the adaptive filter of E108 with the two compiler faults of E111 repaired

Status: instruction gate and stage 1 passed. The rules and expectations below were committed before the first time measurement.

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
