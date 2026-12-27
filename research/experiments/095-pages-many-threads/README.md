# E095: build tuples on huge pages with many threads

Status: measured, both variants rejected, source unchanged (2026-12-27). The question, the candidates, the expectations and the rules were written before the first
measurement.

## Question

E094 put the collected build tuples into blocks of 2 MiB on huge pages. With one thread, `dense_orders_three_columns` (15 million build tuples of 32 bytes) fell from
758 to 587 ms. With 16 threads it rose from 99 to 104 ms, although the page faults fell from 117,800 to about 1,500. Why is the shape slower with 16 threads, and can a
small change remove this cost?

## Candidates

1. The kernel clears a whole 2 MiB page at the first touch. The tuples then come from main memory instead of a warm cache, so that 16 threads are limited by the memory
   bandwidth.
2. The threads wait in the kernel (page fault lock, compaction or zone lock) when many threads ask for huge pages at the same time.
3. Freeing costs time: `munmap` or `madvise` and TLB shootdowns when the workers release the blocks.
4. The work is unequal at the end of `Sink` or in `Finalize` (fewer and larger blocks, the last block mostly empty).
5. The first large block of each of the 16 threads is also paid by medium-sized build sides.

## Part A: method

Binaries `sink` (before E094) and `blocks` (with E094), 16 threads, the shape alone in its process, 10 processes each, the order rotated. The phases are collect
(first `Sink` to last `Combine`), build (`Finalize`) and probe (end of `Finalize` to the end of the query). A measurement build of both sources with timers, which is
not committed, prints the time of each step. `perf record` with the events `cycles:u` and `cycles:k` assigns the cycles to the phases by the time stamp of each
sample. `perf stat` counts the traffic of the memory controllers. `/proc/vmstat` (compaction, huge page fallbacks), `/proc/interrupts` (TLB shootdowns), and the
context switches and page faults of the process are read around the runs. Kernel function names are not available on the server (`kptr_restrict` is 1 and the trace
points are not readable).

## Expectations for part A (written before the measurement)

- Times of one execution with 16 threads: collect takes about 60 % of the total, build about 15 %, probe about 25 %. The whole difference of about 5 ms between `sink`
  and `blocks` lies in collect. Build and probe differ by less than 2 ms.
- Candidate 1: in collect, `blocks` uses 30 to 70 % fewer kernel cycles and 10 to 30 % more user cycles than `sink`. The memory controllers move at most 10 % more
  bytes, and their rate in collect stays below 80 % of the peak of the machine. So I expect candidate 1 to explain the user cycles at most partly.
- Candidate 2: `compact_stall` and `thp_fault_fallback` do not rise during the runs, and the voluntary context switches rise by less than 50 %. I expect the data to
  contradict compaction.
- Candidate 3: releasing the blocks takes less than 3 ms of `Finalize`. TLB shootdowns are fewer with `blocks` than with `sink`.
- Candidate 4: the threads reach `Combine` within 3 ms of each other with both binaries. I expect the data to contradict unequal work.
- Candidate 5: not relevant for this shape, because 16 threads with 2 MiB each are 32 MiB of 458 MiB. It can matter for shapes with few rows per thread.

## Rules (fixed before the first measurement)

Compared are the variant, `blocks` and `control` (a copy of `blocks`), with the isolated script, 6 rounds, the order rotated, 1 and 16 threads.

- (a) With 16 threads, the median of `dense_orders_three_columns` is at least 4 % lower than with `blocks`, and the median of the variant is not above the one of
  `sink` (`sink` is measured in the same run).
- (b) With 1 thread, no shape loses more than 2 % against `blocks`, or, where `control` differs by more on that shape, more than that difference.
- (c) With 16 threads, no shape loses more than 3 %, with the same exception.
- (d) The TPC-H ratio of the variant to `blocks` is at most 1.01 with 16 threads (16 rounds, `REPETITIONS=3`, rotated, valid if `control` is within 0.99 to 1.01, one
  repeat if not) and with 1 thread (4 rounds).
- (e) The peak memory of `dense_orders_three_columns` and of TPC-H query 9 rises by at most 10 %.

If several variants meet all rules, the simplest one wins. If none does, all are rejected, the source stays, and this file explains the cause as far as it is known.
`sink`, `blocks` and the winner are also measured once with 32 threads (4 rounds), without a rule.

At most three variants are built. Not allowed: keeping memory across queries, changing settings of glibc or of the system, and a choice by the name or size of a
benchmark query. A choice by the number of threads is allowed only if part A explains why the best option depends on it. The variants are chosen after part A and
written here before their measurement.

## Part A: result

The cause is that with 16 threads `sink` gets most of its tuple memory again without the kernel, and `blocks` does not. glibc keeps most of the memory of the
128 KiB blocks of `sink` in its arenas from one execution to the next. It gives the memory of the 2 MiB blocks back after every build (`madvise(MADV_DONTNEED)`,
`munmap`), so that the kernel has to clear about 458 MiB again in the next execution. With one thread, glibc gives the memory of `sink` back as well (117,800 faults
per execution, E093), and there the huge pages win.

Medians over 10 processes (memory controllers: 5), 16 threads, per execution (`raw/part-a-analysis.txt`):

| | `sink` | `blocks` |
|---|---|---|
| real time, clean binaries, ms (lowest to highest) | 100.0 (96.0-102.0) | 101.0 (100.0-105.0) |
| collect, ms | 19.9 (19.6-20.5) | 24.4 (24.0-25.5) |
| build, ms | 48.6 (47.4-51.0) | 47.3 (44.0-48.5) |
| probe, ms | 28.5 (26.8-30.5) | 28.1 (27.0-30.7) |
| release of the blocks (in build), ms | 2.1 | 1.2 |
| CPU time of all threads in `Sink`, ms | 208 | 296 |
| collect, cycles in the kernel, 10^9 | 0.38 | 0.83 |
| collect, cycles in user mode, 10^9 | 1.25 | 1.04 |
| collect, page faults | 25,500 | 3,300 |
| collect, DRAM read + write, GiB | 0.69 + 0.31 | 0.78 + 0.42 |
| collect, DRAM rate, GiB/s | 48 | 49 |
| build, DRAM rate, GiB/s | 43 | 44 |
| context switches in collect / build | 32 / 1,857 | 36 / 263 |

Per process (7 to 8 statements): `thp_fault_alloc` 1,842 against 3,174, about 222 more huge pages per execution, which is the size of the tuple blocks (229 huge pages).
`compact_stall` and `thp_fault_fallback` do not rise. TLB shootdowns: 11,983 against 20,760. `raw/clear.cpp` writes 458 MiB with 16 threads into 2 MiB regions: 19.6 ms
when the pages are fresh, 17.1 ms when they are mapped already.

The difference of the real time was smaller in this run (1 ms) than in E094 (5 ms). The difference in collect is 4.5 ms, and the build is 1.3 ms faster with `blocks`.

| Candidate | Verdict |
|---|---|
| 1. clearing and cold memory | **Supported in part.** The kernel cycles of collect more than double, and the DRAM traffic rises by 0.2 GiB at 48 to 49 GiB/s. The cost is the clearing of fresh pages. The part about a warm cache is contradicted: the user cycles fall by 17 %. |
| 2. waiting in the kernel | **Contradicted** for compaction (no stall, no fallback) and for sleeping (context switches do not rise). Spinning on a lock cannot be excluded, because kernel function names are not available. |
| 3. freeing | **Contradicted** as a direct cost: the release takes less time with `blocks` (1.2 against 2.1 ms), although there are more TLB shootdowns. Freeing matters indirectly, because it returns the pages. |
| 4. unequal work | **Contradicted**: the last thread reaches `Combine` 0.9 ms after the median thread with `blocks` and 1.6 ms with `sink`. |
| 5. medium build sides | Does not concern this shape (every thread collects about 29 MiB). **Not examined** beyond that. |

Against the expectations: collect is only about 20 % of the time, not 60 %. The kernel cycles of collect rise instead of falling, and the user cycles fall instead
of rising. The DRAM rate is higher than I expected. There are more TLB shootdowns with `blocks`, not fewer.

## Part B: variants (written after part A and before their measurement)

The cost that part A found is the price of fresh memory. A change that keeps the memory across queries is not allowed, so both variants use small blocks where glibc
keeps their memory.

1. `onethread`: large blocks only if the query runs with one thread. With more threads every block has 4096 tuples, as in `sink`. The choice depends on the number of
   threads because part A shows that glibc keeps the small blocks with 16 threads and returns them with one.
2. `late`: a thread changes to large blocks after 32 MiB instead of 1 MiB, for every number of threads. A thread of this shape collects about 29 MiB with 16 threads
   and 458 MiB with one. The value of 32 MiB is chosen with this shape in mind.

Reusing released blocks for the value array is not tried: the value array is one contiguous array that exists before the blocks are released, so this is not a small
change.

### Expectations

| | `onethread` | `late` |
|---|---|---|
| `dense_orders_three_columns`, 16 threads | as `sink`, 98 to 101 ms, 0 to 4 % below `blocks` | as `sink`, 98 to 102 ms |
| `dense_orders_three_columns`, 1 thread | as `blocks` (within 1 %) | 1 to 3 % slower than `blocks` |
| other shapes with 8 million build rows, 1 thread | as `blocks` | 1 to 3 % slower |
| TPC-H ratio to `blocks`, 16 threads | 1.00 to 1.02 | 1.00 to 1.02 |
| peak memory of TPC-H query 9 | about 15 % above `blocks` | about 10 to 15 % above `blocks` |

I expect both variants to miss rule (e), because E094 lowered the peak memory of query 9 with 16 threads by 13.5 %, and a variant that uses small blocks there gives
this back. I expect rule (a) to be uncertain for both.

## Part B: result

Both variants are rejected. The source stays as in E094. The diffs of the variants are in `raw/onethread.patch` and `raw/late.patch`.

Binaries: `sink`, `blocks`, `control95` (a copy of `blocks`), `onethread` and `late` (`raw/b/environment.txt`). The VPN of the laptop dropped during the night. The
measurement ran detached on the server and was not affected (`raw/partb.log`).

### Shapes

Median over 6 rounds of the per-round medians (32 threads: 4 rounds), ms; for every binary except `blocks` the change against `blocks` in %
(`raw/evaluate_b.py b`).

1 thread:

| Shape | `blocks` | `sink` | `control95` | `onethread` | `late` |
|---|---|---|---|---|---|
| `sparse_one_column` | 513.5 | +8.7 | -0.1 | -0.7 | +1.9 |
| `sparse_one_null` | 523.0 | +0.6 | +0.0 | -0.7 | +1.7 |
| `sparse_three_columns` | 1085.5 | +8.2 | -0.0 | -0.2 | +0.8 |
| `sparse_text` | 973.0 | +0.7 | +0.2 | +0.8 | +0.7 |
| `sparse_ten_percent_match` | 652.0 | +6.4 | -0.2 | -0.5 | +1.5 |
| `sparse_duplicates` | 420.0 | +5.2 | -0.5 | -0.5 | +1.7 |
| `dense_duplicates` | 303.0 | +7.4 | -0.3 | +0.2 | +1.8 |
| `dense_skewed` | 259.0 | +9.5 | +0.4 | +1.2 | +2.1 |
| `dense_three_columns` | 1245.5 | -0.7 | -0.8 | -0.4 | -0.4 |
| `dense_orders_three_columns` | 587.5 | +27.8 | -0.1 | -0.1 | +0.8 |

16 threads:

| Shape | `blocks` | `sink` | `control95` | `onethread` | `late` |
|---|---|---|---|---|---|
| `sparse_one_column` | 88.0 | -0.6 | +1.1 | -0.6 | -1.7 |
| `sparse_one_null` | 91.0 | -0.5 | +0.5 | -0.5 | -2.2 |
| `sparse_three_columns` | 149.0 | +0.7 | -2.3 | +1.7 | +0.7 |
| `sparse_text` | 157.0 | -1.3 | +0.3 | -1.3 | -1.9 |
| `sparse_ten_percent_match` | 99.5 | +0.0 | +0.5 | -1.0 | -1.5 |
| `sparse_duplicates` | 70.0 | +0.0 | +1.4 | +1.4 | -2.1 |
| `dense_duplicates` | 44.0 | +6.8 | +4.5 | +3.4 | +1.1 |
| `dense_skewed` | 42.0 | +1.2 | -2.4 | -2.4 | -1.2 |
| `dense_three_columns` | 126.5 | -1.6 | -1.2 | -1.2 | -1.2 |
| `dense_orders_three_columns` | 103.5 | -6.8 | -0.5 | -4.3 | -1.4 |

32 threads (no rule; `control95` was not part of this run):

| Shape | `blocks` | `sink` | `onethread` | `late` |
|---|---|---|---|---|
| `sparse_one_column` | 88.0 | -3.4 | -2.3 | -3.4 |
| `sparse_one_null` | 90.5 | -3.9 | -2.8 | -2.8 |
| `sparse_three_columns` | 145.0 | -4.5 | -3.4 | -3.8 |
| `sparse_text` | 159.0 | -1.6 | -1.9 | -2.2 |
| `sparse_ten_percent_match` | 96.5 | -3.1 | -2.6 | -3.6 |
| `sparse_duplicates` | 68.0 | +0.7 | -1.5 | -0.7 |
| `dense_duplicates` | 43.5 | +4.6 | +4.6 | +6.9 |
| `dense_skewed` | 43.0 | -4.7 | -4.7 | -3.5 |
| `dense_three_columns` | 126.0 | +0.0 | +0.0 | +0.0 |
| `dense_orders_three_columns` | 91.5 | +3.8 | +3.3 | +3.3 |

With 32 threads `dense_orders_three_columns` takes 91.5 ms with `blocks` and 95.0 ms with `sink`, so the cost of E094 on this shape does not occur there. Several other
shapes are 3 to 5 % slower with `blocks` than with `sink` with 32 threads; without a control this was not examined.

### Peak memory

Median of 5 processes, MiB of `blocks`, and the change against `blocks`:

| Query | `blocks` | `sink` | `control95` | `onethread` | `late` |
|---|---|---|---|---|---|
| `dense_orders_three_columns` | 1012 | -0.3 % | -0.1 % | -0.3 % | -0.4 % |
| TPC-H query 9 | 1267 | +15.2 % | +0.0 % | +15.9 % | +15.6 % |

### TPC-H

Ratio to `blocks` of the sums of the per-query medians, paired by round (`raw/tpch_ratios.py b/tpch 16 16` and `b/tpch 1 4`):

| Run | Binary | median | min | max |
|---|---|---|---|---|
| 16 threads, 16 rounds (valid) | `control95` | 1.0000 | 0.943 | 1.087 |
| | `onethread` | 1.0022 | 0.949 | 1.096 |
| | `late` | 0.9934 | 0.917 | 1.060 |
| 1 thread, 4 rounds | `control95` | 1.0010 | 1.000 | 1.010 |
| | `onethread` | 1.0001 | 0.990 | 1.003 |
| | `late` | 1.0055 | 0.999 | 1.013 |

With 16 threads single rounds spread from 0.92 to 1.10, also for the control. Only the median over 16 rounds is meaningful there.

### The rules

| Rule | `onethread` | `late` |
|---|---|---|
| (a) 16 threads, `dense_orders_three_columns` | **not met**: -4.3 %, but 99.0 ms is above the 96.5 ms of `sink` | **not met**: -1.4 % |
| (b) 1 thread, no shape | met: at most +1.2 % | **not met**: `dense_skewed` +2.1 % (control +0.4 %) |
| (c) 16 threads, no shape | met: `dense_duplicates` +3.4 %, inside the exception (control +4.5 %) | met: at most +1.1 % |
| (d) TPC-H | met: 1.0022 and 1.0001 | met: 0.9934 and 1.0055 |
| (e) peak memory | **not met**: TPC-H query 9 +15.9 % | **not met**: TPC-H query 9 +15.6 % |

As expected, both variants miss rule (e): the small blocks give back the memory that E094 saved on query 9. With 16 threads neither variant reaches the time of `sink`
on the shape, although `onethread` collects in blocks of the same size; why it stays 2.5 ms above `sink` was not examined.
