# E089: one check of the capacity per match

Status: kept (2026-12-26). The expectation was written before the measurement.

## Question

For build sides with duplicates, the probe appends every match to a list of probe rows and to one list per value, with `push_back`. Each call compares the size with the
capacity and writes the size back to memory. The function that contains this loop takes 52 to 64 % of the time of the shapes with duplicates (one thread, GCC,
`raw/profile-gcc-and-clang.txt`). Clang is 8 to 15 % faster for these shapes (E087). Does it help to check the capacity once per match?

## Change

The lists keep their length, which is their capacity now, and one counter says how many matches they hold. If the counter reaches the capacity, all lists grow together.

## Hypothesis (scale factor 10 data)

- `dense_duplicates`, `dense_skewed`, `sparse_duplicates`, one thread: 5 to 15 % less time; with 16 threads 0 to 8 %.
- All other shapes and TPC-H: unchanged, because they have unique keys or few matches with duplicates.

## Result

Medians in ms of the extension with one thread (3 rounds) and with 16 threads (4 rounds). Before is the state of E088.

| Shape | 1 thread: before | after | change | 16 threads: before | after | change |
|---|---|---|---|---|---|---|
| sparse_duplicates | 497 | 426 | -14 % | 72 | 68 | -6 % |
| dense_duplicates | 335 | 322 | -4 % | 46 | 46 | 0 % |
| dense_skewed | 292 | 278 | -5 % | 44 | 41 | -7 % |

The other seven shapes change by at most 2 %, except `sparse_one_null` with one thread (535 to 580 ms, see below).

Compared with the hypothesis:

- `sparse_duplicates` gains 14 % with one thread, at the upper end of the expected 5 to 15 %.
- The hypothesis was wrong for the dense shapes with one thread: `dense_duplicates` and `dense_skewed` gain only 4 to 5 %, at or below the lower end of the expected range.
- With 16 threads, the three shapes gain 0 to 7 %, inside of the expected 0 to 8 %.
- `sparse_one_null` has two levels with one thread, about 525 to 545 ms and 565 to 585 ms per round. Both binaries reach both levels in the measurements of E089 and E090,
  so a change of 8 % on this shape says nothing about the change of the code.
- In E087, Clang took 420, 307 and 270 ms for these three shapes with one thread, and GCC 494, 340 and 294 ms. So a part of the difference is closed for the dense shapes, and
  nearly all of it for `sparse_duplicates`. Clang was not measured again.

## TPC-H

The 22 queries with joins and aggregation. The rules were fixed before each of the two runs below: keep the change if the median over the rounds of the ratio
after/before, paired by round, is at most 1.01.

**The first run missed the limit.** With 16 threads and 8 rounds, the median ratio was 1.014, and single rounds ranged from 0.96 to 1.08. TPC-H query 6, which has no
join, was among the slower queries (13 instead of 14 ms, at a resolution of 1 ms). DuckDB's own join gave 1.002 in the same run.

A limit of 1 % is below what such a run can resolve. So a second and last run was made, with more rounds and with a control: a copy of the binary before the change,
measured like a third binary. The run is valid if the control gives 0.99 to 1.01. The limit of 1.01 had to hold with 16 threads and with one thread.

| Ratio of the TPC-H sums | 16 threads, 16 rounds: median | min | max | 1 thread, 4 rounds: median | min | max |
|---|---|---|---|---|---|---|
| control / before (no change) | 0.992 | 0.907 | 1.068 | 0.997 | 0.987 | 1.014 |
| after E089 / before | 0.998 | 0.935 | 1.052 | 0.998 | 0.997 | 1.000 |

The run is valid, and the change is within the limit. It makes TPC-H neither faster nor slower by an amount that these runs can show.

The user instructions of one run of the 22 queries with one thread are 141.00 billion for the control, 140.92 billion before and 141.24 billion after the change
(+0.2 %). So the gain on the shapes does not come from fewer instructions in the program as a whole, and this count does not say where it comes from.

## Tests

Tests of the final version (E089 and E090): 286 comparisons with DuckDB's results without a difference, `make daily` 145 of 145, AddressSanitizer and
UndefinedBehaviorSanitizer 286 comparisons without a report, ThreadSanitizer 286 comparisons without a report (control with a removed lock: 31 reports).

Raw data: `raw/` (shapes and profiles), `../090-sink-loops/raw/rerun/` (first TPC-H run) and `../090-sink-loops/raw/final-test/` (second run, with the instruction counts).
