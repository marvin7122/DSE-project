# E093: join shapes in a process of their own

Status: done (2026-12-26). The cause is found (page faults). The forced inlining is rejected by part (b) of the rule. The questions, the expectations and the rules
were written before the measurement.

## Question

`run_shapes.sh` measures the ten join shapes one after another in one DuckDB process per round. The shape
`dense_orders_three_columns` (lineitem with orders, 15 million build rows with three values each) takes about 680 ms with
`sink` and `stable`, but about 590 ms with `text` and `stable-text` (each with the patch of E091), although it has no text
column and executes the same instructions. Alone in a process of its own, the difference disappears. The patch of E091
changes how an earlier shape (`sparse_text`) allocates memory.

1. What makes the time of this shape depend on the shapes before it? (part A, measurement only)
2. Does a measurement with one process per shape give the same time for the same binary? (part B)
3. E092 rejected the forced inlining (step 1 of its `change.patch`) by its rule, only because of
   `dense_orders_three_columns` (14 %). Does the change pass a rule with the better measurement? (part C)
4. If page faults or missing huge pages are the cause, which allocations are concerned? (part D, only an analysis)

## Part A: the cause

With one thread, for `sink`: the shape (a) alone in its process, (b) directly after `sparse_text` in the same process, and
(c) after all shapes, as today. Each in 6 processes with 5 measured repetitions after a warm-up, the order rotated. (a) and
(c) also with `text`. Times are recorded without any instrument (real, user and system time of the DuckDB timer). The
counters come from other processes with the same statements: `perf stat` around every query (page faults, cycles in user
and kernel mode, instructions, dTLB load misses) and samples of `AnonHugePages` and `Rss` from `smaps_rollup`. No system
setting is changed.

Expectation: in (c), `sink` is slower than in (a) mainly in system time, with more page faults or fewer huge pages. (b) is
near (c) for `sink` if `sparse_text` alone leaves the state, and near (a) otherwise. If the counters point to the memory
allocator, one more check may set `GLIBC_TUNABLES` in the environment of the measured process to see whether the
difference follows it. A statement counts as shown only if a counter or a changed environment supports it; otherwise it is
called likely.

## Part B: one process per shape

`run_shapes_isolated.sh` runs every shape in a process of its own, with a warm-up and 5 measured repetitions, and writes
the same CSV format as `run_shapes.sh`. It is checked with `sink` against `control` (a copy of `sink`), with 1 and 16
threads, 6 rounds, the order of the binaries rotated.

Expectation: the largest difference over the ten shapes is at most 3 % with 1 thread and at most 5 % with 16.

A value is the median over the 6 rounds of the per-round medians. A difference is the ratio of two such values minus one.

## Part C: the forced inlining judged again

Measured with `run_shapes_isolated.sh`, 1 thread, 6 rounds, rotated (`sink`, `control`, `stable`, `stable-text`, in the same
rounds as part B), and 16 threads for `sink`, `control` and `stable`.

Rule, fixed before the measurement. The change is applied if

- (a) the largest difference between `stable` and `stable-text` over the eight shapes without text (all except
  `sparse_text` and `dense_three_columns`) is at most 5 % with 1 thread, and
- (b) no shape is more than 3 % slower with `stable` than with `sink` with 1 thread, and none more than 5 % with 16 threads.

TPC-H is not repeated: E092 has a valid run with a ratio of 0.9995. If (a) and (b) hold, step 1 (without the alignment
flags) goes into the source, `build67.sh` runs all comparisons and `make daily`, and `checks.sh` runs the sanitizers on the
final source. Otherwise the change is rejected for good.

E092 rejected this change. It is judged again because its rule used a measurement in which the time of one shape depends on
the shapes before it, so that the rule could not separate the effect of the compiled code from the effect of the process.
The new rule is judged on new runs only.

## Result

### Part A: the cause is page faults

The join writes its build tuples into blocks of 4096 tuples (`BuildPartState::tuple_blocks`, 131,072 bytes each, 458 MiB for 15 million rows) and frees them when
the table is built. glibc gives this memory back to the kernel, and the next execution gets it again page by page. How much glibc keeps depends on what ran before
in the process.

One thread, `dense_orders_three_columns`, times without any instrument, median of 30 repetitions (lowest to highest) in ms:

| Arrangement | Binary | real | user | system |
|---|---|---|---|---|
| (a) alone | `sink` | 760 (747-781) | 580 | 180 |
| (b) after `sparse_text` | `sink` | 720 (705-731) | 580 | 136 |
| (c) after all shapes | `sink` | 691 (677-709) | 577 | 113 |
| (a) alone | `text` | 764 (752-777) | 581 | 183 |
| (c) after all shapes | `text` | 591 (578-680) | 571 | 18 |

Counters from separate processes, medians. `perf stat` and the memory samples slow the query down (882 ms instead of 760 in (a)), so only the counts are used.

| Arrangement | Binary | page faults | cycles:k (million) | cycles:u (million) | instructions:u (million) | dTLB load misses (thousand) | AnonHugePages before / highest during (MiB) | Rss highest (MiB) |
|---|---|---|---|---|---|---|---|---|
| (a) | `sink` | 117,796 | 1163 | 3057 | 10,756 | 784 | 0 / 360 | 1802 |
| (b) | `sink` | 88,892 | 880 | 3055 | 10,756 | 795 | 2 / 362 | 2175 |
| (c) | `sink` | 69,334 | 720 | 3077 | 10,756 | 683 | 182 / 542 | 2758 |
| (a) | `text` | 117,794 | 1165 | 3073 | 10,755 | 765 | 0 / 360 | 1815 |
| (c) | `text` | 747 | 118 | 3085 | 10,755 | 594 | 175 / 535 | 2884 |

There are no major faults. User time, user cycles and instructions are the same in all arrangements; only the kernel part differs. 117,796 faults of 4 KiB are
460 MiB, the size of the tuple blocks. `AnonHugePages` rises by 360 MiB in every arrangement, the size of the value array of the table (15 million times 24 bytes),
so huge pages do not explain the difference.

Two levels: `text` in (c) has five rounds at about 580 to 597 ms and one process whose five repetitions are all at 675 to 680 ms. The level belongs to a process, not
to a single repetition. The other arrangements have one level.

The causal check, run after parts B and C (`raw/x/`), sets `GLIBC_TUNABLES=glibc.malloc.mmap_threshold=33554432:glibc.malloc.trim_threshold=4294967296` for the
measured process, so that glibc keeps freed memory. 6 rounds of times and one of counters, `sink`:

| Arrangement | glibc | real (ms) | system (ms) | page faults |
|---|---|---|---|---|
| (a) | default | 768 | 184 | 117,793 |
| (a) | keeps memory | 586 | 18 | 614 |
| (c) | default | 690 | 110 | 69,493 |
| (c) | keeps memory | 587 | 17 | 538 |

Shown:

- The differences between (a), (b), (c) and between `sink` and `text` are kernel time for page faults.
- The difference disappears if glibc keeps the freed memory, so the faults come from memory that glibc returns.
- The faults happen where `PhysicalUnchainedJoin::Sink` writes the tuple blocks (`raw/x/faults.txt`, `perf record` of the whole process; the other large group of
  faults there is in DuckDB's own join, which runs in every second statement).
- In (a), the first execution maps the blocks one by one (3626 `mmap` calls of 135,168 bytes), and later ones take them from the heap, which grows in small steps and
  is cut by 457 to 458 MiB when the blocks are freed (`raw/x/strace-a.txt.gz`). glibc raises its `mmap` threshold to the size of the freed block, and its trim
  threshold to twice that, which is far below 458 MiB.

Only likely: after other shapes, part of the heap stays because something that lives longer is allocated above the freed blocks, or because a larger freed block
raised the thresholds. Which of the two it is, and what the patch of E091 changes there, was not measured.

Against the expectation: it was wrong for (c). The shape is not slower after all shapes but faster than alone (691 against 760 ms). (b) is between the two.

### Part B: one process per shape

`run_shapes_isolated.sh`, 6 rounds, median of the per-round medians, change in %:

| Shape | 1 thread: `sink` (ms) | `control`/`sink` | 16 threads: `sink` (ms) | `control`/`sink` |
|---|---|---|---|---|
| `sparse_one_column` | 540 | -0.1 | 88 | +0.6 |
| `sparse_one_null` | 528 | **+7.6** | 92 | -0.5 |
| `sparse_three_columns` | 1182 | -0.3 | 152 | +1.0 |
| `sparse_text` | 980 | +0.0 | 156 | -0.3 |
| `sparse_ten_percent_match` | 674 | **-3.3** | 100 | -0.5 |
| `sparse_duplicates` | 442 | +0.0 | 70 | +0.7 |
| `dense_duplicates` | 324 | +0.3 | 46 | +1.1 |
| `dense_skewed` | 284 | -0.2 | 42 | +3.6 |
| `dense_three_columns` | 1236 | +0.2 | 124 | +0.0 |
| `dense_orders_three_columns` | 764 | -0.4 | 102 | -2.0 |

The expectation is **not met with one thread**: the largest difference of the same binary is 7.6 % (at most 3 % was expected). With 16 threads it is met (3.6 %, at
most 5 %). With one thread, `sparse_one_null`, `sparse_one_column` and `sparse_ten_percent_match` still have two levels about 40 to 50 ms apart: all repetitions of a
process are at one of them, and the same binary gets both (`sink` on `sparse_one_null`: 528, 521, 524, 570, 528, 571). The cause of these levels was not examined.

The script does remove the dependence on earlier shapes: `stable-text` against `stable` on `dense_orders_three_columns` is -0.2 % (E092 with all shapes in one
process: -14 %). But a shape alone is in the state in which glibc returns the most memory, so its time contains about 180 ms of page faults. Because the expectation
is not met, `PROTOCOL.md` is not changed.

### Part C: forced inlining

| Shape | 1 thread: `sink` | `stable` | `stable-text` | `stable`/`sink` | `stable-text`/`stable` | 16 threads: `sink` | `stable` | change |
|---|---|---|---|---|---|---|---|---|
| `sparse_one_column` | 540 | 534 | 534 | -1.1 | +0.1 | 88 | 89 | +0.6 |
| `sparse_one_null` | 528 | 566 | 564 | **+7.2** | -0.3 | 92 | 92 | -0.5 |
| `sparse_three_columns` | 1182 | 1159 | 1154 | -2.0 | -0.4 | 152 | 152 | -0.3 |
| `sparse_text` (has a text) | 980 | 972 | 1250 | -0.9 | +28.5 | 156 | 154 | -1.0 |
| `sparse_ten_percent_match` | 674 | 652 | 653 | -3.3 | +0.2 | 100 | 100 | -1.0 |
| `sparse_duplicates` | 442 | 415 | 414 | -6.2 | -0.2 | 70 | 66 | -5.0 |
| `dense_duplicates` | 324 | 322 | 322 | -0.3 | +0.0 | 46 | 45 | -3.2 |
| `dense_skewed` | 284 | 280 | 282 | -1.6 | +0.9 | 42 | 42 | -1.2 |
| `dense_three_columns` (has a text) | 1236 | 1238 | 1240 | +0.2 | +0.2 | 124 | 124 | -0.4 |
| `dense_orders_three_columns` | 764 | 770 | 769 | +0.9 | -0.2 | 102 | 100 | -2.4 |

- (a) is met: the largest difference between `stable` and `stable-text` over the shapes without text is 0.9 %.
- (b) is **not met**: `sparse_one_null` is 7.2 % slower with `stable` than with `sink` with one thread. With 16 threads no shape is more than 0.6 % slower.

The change is rejected for good, and the source is unchanged. E092 rejected it first; it was judged again here because the rule of E092 used a measurement in
which the time of one shape depends on the shapes before it. The copy of `sink` differs from `sink` by 7.6 % on the same shape, so this failure of (b) may well be
one of the two levels and not an effect of the change. The rule was fixed before the measurement and names no exception, so it decides.

`build67.sh`, `make daily` and the sanitizers did not run, because no source changed.

### Part D: what the next experiment could gain

- Allocation: `BuildPartState<Tuple>::tuple_blocks` (`physical_unchained_join.cpp`), 3663 `std::vector<Tuple>` of 4096 tuples of 32 bytes, 458 MiB, freed in `Finalize`.
- The value array of `BasicDenseKeyTable` (343 MiB, huge pages) is mapped and unmapped in every execution as well, but takes few faults.
- At most 182 of 768 ms (24 %) alone, and 103 of 690 ms (15 %) after all shapes, can be saved with one thread (the "keeps memory" rows above).
- Other shapes collect their tuples in the same way; their possible gain was not measured, nor were 16 threads.

Raw data: `raw/` (`a/`, `bc/`, `x/`, scripts, evaluations). The counters are in `counters.tar.gz`; unpack it in place before `raw/scripts/eval_a.py`.
