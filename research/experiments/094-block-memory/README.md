# E094: build tuples in blocks on huge pages

Status: kept (2026-12-26). The hypothesis and the rules were written before the change and the measurement.

## Question

E093 found that the threads of the build collect their tuples in blocks of 4096 tuples (128 KiB with 32 bytes per tuple), that glibc returns this memory to the kernel
after the build, and that the next execution takes about 117,000 page faults of 4 KiB to get it again (458 MiB for lineitem with orders). Can huge pages make these
faults cheap?

## Change

1. The blocks of a build thread grow. The first blocks hold 4096 tuples and come from the normal allocator, so that small build sides cost nothing extra. Once the
   blocks of the thread have room for 1 MiB, every new block is a region of 2 MiB (65,536 tuples of 32 bytes or 131,072 of 16 bytes), aligned to 2 MiB, with
   `madvise(MADV_HUGEPAGE)`.
2. A block is an `UninitializedArray`, which already allocates such storage (E004), plus the number of its tuples.
3. The functions that read the tuples get them as ranges of at most 4096 tuples, so that the work of the build threads is split as before.
4. The right and outer join keeps its blocks: its row numbers need blocks of one size.
5. The workers still free the blocks. No memory is kept across queries, and no setting of glibc is changed.

## Hypothesis

- `dense_orders_three_columns` takes 12 to 20 % less time with one thread (at most 24 %, the bound of E093) and 0 to 15 % less with 16 threads.
- Other shapes with large build sides take 0 to 5 % less time.
- The page faults of `dense_orders_three_columns` alone in its process fall from 117,800 to below 15,000.

## Rules

Binaries: `sink` (source of commit eea791e), `control` (a copy of `sink`), `blocks` (the change). Shapes are measured with
`../093-fresh-process/run_shapes_isolated.sh`, 6 rounds, the order rotated, 1 and 16 threads. A value is the median over the rounds of the per-round medians. The change
is kept if all four hold, otherwise it is rejected.

- (a) `dense_orders_three_columns` with one thread: every round of `blocks` is faster than every round of `sink`.
- (b) No shape is slower than with `sink` by more than 3 % with 1 thread and 5 % with 16. Where `control` differs from `sink` by more on that shape, the limit is that
  difference.
- (c) TPC-H, 16 threads, 16 rounds, order rotated, `REPETITIONS=3`: ratio to `sink` at most 1.01. The run is valid if `control` is from 0.99 to 1.01; an invalid run is
  repeated once. In addition 1 thread, 4 rounds: ratio at most 1.01. The ratio is the median over the rounds of the ratio of the sums of the per-query medians, paired by
  round.
- (d) The maximum resident set of `dense_orders_three_columns` and of TPC-H query 9 with 16 threads rises by at most 10 % (median of 5 processes that run only the
  query with the unchained join).

Also measured, without a rule: the page faults of `dense_orders_three_columns` and `sparse_one_null` alone in their processes, `sink` and `blocks`, and whether the two
levels of `sparse_one_null` (E093) disappear.

## Result

The change is kept: all four rules hold. Binaries: `sink` and `control` are identical files, `blocks` is the change (`raw/environment.txt`).

With one thread, `dense_orders_three_columns` takes 22.5 % less time. With 16 threads it takes 4.5 % more, although 0 to 15 % less was expected.

### Shapes

Median over 6 rounds of the per-round medians, ms, change against `sink` in %:

| Shape | 1 thread: `sink` | `control` | `blocks` | 16 threads: `sink` | `control` | `blocks` |
|---|---|---|---|---|---|---|
| `sparse_one_column` | 558 | -3.5 | -8.2 | 88 | +0.6 | +0.0 |
| `sparse_one_null` | 570 | -3.9 | -8.4 | 91 | +0.5 | +0.5 |
| `sparse_three_columns` | 1181 | -0.2 | -8.1 | 153 | +0.7 | -1.3 |
| `sparse_text` | 974 | +0.6 | +0.6 | 155 | +0.0 | +1.9 |
| `sparse_ten_percent_match` | 696 | +0.4 | -6.6 | 99 | +1.0 | +1.0 |
| `sparse_duplicates` | 442 | +0.0 | -5.1 | 70 | -0.7 | +2.9 |
| `dense_duplicates` | 326 | -0.2 | -6.6 | 46 | +0.0 | +0.0 |
| `dense_skewed` | 283 | -0.9 | -7.8 | 41 | +1.2 | +1.2 |
| `dense_three_columns` | 1236 | +0.0 | +0.4 | 124 | +0.0 | +0.8 |
| `dense_orders_three_columns` | 758 | -0.2 | -22.5 | 99 | +0.5 | +4.5 |

### Page faults

Per execution, one thread, shape alone in its process, median (lowest to highest) of 30 executions in 6 processes:

| Shape | `sink` | `blocks` |
|---|---|---|
| `dense_orders_three_columns` | 117,801 (117,502-117,829) | 1,487 (1,408-1,525) |
| `sparse_one_null` | 31,960 (1,266-31,975) | 962 (938-1,126) |

`sparse_one_null` had two levels with `sink`: one process took about 3,000 faults per execution and five took about 32,000. With `blocks` every process takes about 1,000,
and its six round times lie between 520 and 523 ms (`sink`: 520 to 572). The two levels of E093 disappear, and page faults are their likely cause: faults and times
were measured in different processes.

### Peak memory

Maximum resident set with 16 threads, MiB, median of 5 processes:

| Query | `sink` | `control` | `blocks` |
|---|---|---|---|
| `dense_orders_three_columns` | 1008 | 1009 (+0.0 %) | 1011 (+0.2 %) |
| TPC-H query 9 | 1465 | 1456 (-0.6 %) | 1267 (-13.5 %) |

### TPC-H

Ratio to `sink` of the sums of the per-query medians, paired by round:

| Run | Binary | median | min | max |
|---|---|---|---|---|
| 16 threads, first (not valid) | `control` | 1.0100 | 0.934 | 1.076 |
| | `blocks` | 1.0011 | 0.891 | 1.052 |
| 16 threads, second (valid) | `control` | 0.9936 | 0.943 | 1.038 |
| | `blocks` | 0.9877 | 0.958 | 1.043 |
| 1 thread, 4 rounds | `control` | 0.9985 | 0.993 | 1.002 |
| | `blocks` | 0.9823 | 0.977 | 0.988 |

The control of the first run was just above the limit of 1.01, so the run was repeated once, as the rule says.

### The rules

- (a) met: with one thread, the six rounds of `blocks` take 586 to 588 ms and those of `sink` 751 to 768 ms.
- (b) met: with one thread no shape is more than 0.6 % slower; with 16 threads the largest increase is 4.5 % (limit 5 %).
- (c) met: 0.9877 with 16 threads in the valid run, 0.9823 with one thread.
- (d) met: +0.2 % and -13.5 %.

Compared with the hypothesis:

- One thread: the expectation of 12 to 20 % on `dense_orders_three_columns` is exceeded (22.5 %, below the bound of 24 %). The other shapes with large build sides gain
  about 5 to 8 %, more than the expected 0 to 5 %; the two shapes with a text column (`sparse_text`, `dense_three_columns`) do not change. `sink` and `control`
  have two levels on `sparse_one_column` and `sparse_one_null`, so their changes on these two shapes are less certain.
- 16 threads: the expectation was **not met**. `dense_orders_three_columns` got slower: the six rounds of `blocks` take 100 to 107 ms, those of `sink` 97 to 101 ms, and
  `control` differs by 0.5 %. The cause was not examined. The server has `transparent_hugepage/defrag` set to `madvise`, so a fault on an advised region may wait for
  the kernel to make a huge page free; this is a possible cause, not a measured one.
- The page faults fall far below the expected 15,000.

## The change

`src/tuple_blocks.h`: `TupleBlock` is an `UninitializedArray` (which already maps arrays from 2 MiB on huge pages) with the number of its tuples, move-only.
`TupleBlocks` is the growing list. A block type needs no new allocation code, and a `std::vector` with its own allocator would have changed the same signatures,
because the type of such a vector differs as well. The table builds, the scan filters and the NULL markers now take a list of spans, at most 4096 tuples each for the
builds. The right and outer join keeps its blocks of 4096 rows, because its row numbers are block times 4096 plus place; it hands out spans of them.

## Tests

New unit tests in `tests/tuple_blocks_test.cpp` (full block, move, change from small to large blocks with its alignment, ranges, taking over and releasing blocks).
No comparison query was added: `value_rows` with one thread (200,000 rows, with NULL in several columns) already reaches the large blocks. 316 comparisons with DuckDB
ran without a difference and `make daily` passed 149 of 149 (`raw/build-blocks.log`; again after two test functions were split for the linter). The first build failed to compile the extension (a span argument did not deduce
its type); its test line is from an old binary and counts nothing (`raw/build-blocks-first-failed.log`).

`checks.sh` on the final source: AddressSanitizer and UndefinedBehaviorSanitizer with assertions, 316 comparisons without a failure; ThreadSanitizer, 316 comparisons with 0
reports, and the control build without the lock in `Combine` gives 44 reports (`raw/checks.txt`).

Raw data: `raw/`.
