# E112: fresh profile of the state after E109, and three new ideas

Binary `packed6` (source of merge 8607213; `packed6-control` is a copy), TPC-H SF 10 and the ten shapes, 1 and 16
threads. The server was shared with other experiments; every measurement held the build lock for one round. All `v-*`
sources are throwaways; their changes are in `throwaway-*.patch` and are not part of the source.

## Against DuckDB's own join (3 rounds, both binaries; `compare-summary.txt`)

| | DuckDB | Ours | Ours / DuckDB |
|---|---|---|---|
| TPC-H, 1 thread (ms) | 11018 | 7849 | 0.712 |
| TPC-H, 16 threads (ms) | 1214 | 876 | 0.722 |
| Shapes, 1 thread (ms) | 15073 | 6365 | 0.422 |
| Shapes, 16 threads (ms) | 1548 | 922 | 0.596 |

Gain least, 1 thread: TPC-H queries 20 (1.021), 19 (1.004), 1 and 6 (1.00), 12 (0.978), 11 (0.971), 17 (0.960); shapes
`sparse_three_columns` (0.572), `sparse_duplicates` (0.546). With 16 threads: `sparse_text` (0.795),
`sparse_three_columns` (0.760). Largest times of ours, 1 thread: queries 9 (820 ms), 13 (810), 21 (727), 10 (620),
1 (606), 18 (487); shapes `dense_three_columns` (1230), `sparse_three_columns` (1079).

## Profile (`profile.txt`)

- TPC-H, 16 threads, share of cycles: scan and decompression 25 %, kernel 14 %, our joins and aggregation 15 %, filters
  that joins send to the scans 6 %, DuckDB's aggregation 2.9 %, DuckDB's row format 3.0 %.
- Our share per query: query 18 52 %, query 9 41 %, queries 20 and 21 23 %, query 13 19 %; queries 1, 6, 19: 0 %.
- Shapes: the probe of the bucket table is half of the cycles and three quarters of the DRAM fills of the sparse shapes;
  `dense_three_columns` spends its time in `TupleDataTemplatedGather`.

## Proposed ideas

None is started. TPC-H shares are of the totals above.

### 68. A filter on one key column for joins with several key columns

With two or more equality conditions, neither DuckDB nor the extension sends a bitmap to the scan, only the smallest and
largest value. Count (`plans.txt`): in query 9 all 59,986,052 rows of `lineitem` reach the join on
(`l_partkey`, `l_suppkey`) and 3,261,613 (5.4 %) match; in query 20, 9,099,165 rows reach the semi join and 98,107
(1.1 %) match.

Bound: a query rewrite adds a semi join on `l_partkey` or `l_suppkey` alone, whose bitmap goes to the scan
(`composite.py`, results equal, 4 rounds). It includes the cost of the extra semi join and of its build side, so a
filter sent by the composite join itself should gain at least as much.

| Query | 1 thread (ms) | 16 threads (ms) |
|---|---|---|
| 9 | 820 to 764 (-6.8 %) | 95.5 to 86.0 (-10 %) |
| 20 | 364 to 312 (-14 %), from 1.03 to 0.88 of DuckDB's 354 | 34.5 to 31.0 (-10 %) |
| 5 | 273 to 279 (+2 %) | 34.5 to 37.5 (+9 %, rounds overlap) |

- Affects: queries 9 and 20 (about 1.4 % of TPC-H with 1 thread). No shape. Query 5 shows that a scan that another
  filter already reduced gains nothing.
- Change: one bitmap per key column whose distinct build values are few in their range, sent with DuckDB's selectivity
  threshold, which turns off a filter that rejects little.
- Chance high, effort low to medium.
- Rule: queries 9 and 20 at least 5 % faster with 1 thread (over three layouts), no query more than 2 % slower than the
  control, results equal.

### 69. The dense aggregation returns only the groups that pass the `HAVING`

Query 18 returns 15 million groups to a filter `sum(l_quantity) > 300` that keeps very few.

Bound: a throwaway tests the sum in `collect_groups` (`throwaway-having.patch`, results equal, 4 rounds): query 18
489.5 to 432.5 ms with 1 thread (-11.6 %, control -0.1 %), 63 to 62 ms with 16 threads (-1.6 %, within the control's
1.6 %).

- Affects: query 18 with 1 thread (0.7 % of TPC-H). No shape.
- Change: an optimizer rule moves a comparison of an aggregate with a constant into the dense aggregation.
- Chance high, effort medium.
- Rule: query 18 at least 8 % faster with 1 thread, nothing else more than 2 % slower, results equal, tests with `NULL`
  sums.

### 70. Integer build columns stay in the tuple although a text column needs a stored row

`dense_three_columns` returns a price, a size and a text of the build side; because of the text, all three come from the
stored row.

Where the two thirds of E109 go (`coded-summary.txt`; `rowsmall` reads the value array as usual but always one of the
first rows):

| Time (ms) | 1 thread | 16 threads |
|---|---|---|
| Unchanged | 1227 | 124.6 |
| Stored rows always in the cache | 449 | 41.4 |
| Values and rows always in the cache | 411 | 41.2 |
| Misses on stored rows | 778 (63 %) | 83 (67 %) |
| Misses on the value array | 38 (3 %) | about 0 |
| Only the text column from the build side | 803 | 89.4 |
| Only the two integer columns (no stored row) | 269 | 26.6 |
| No build column | 184 | 21.8 |
| Brand as an integer code, all three in the tuple | 311 | 31.8 |

So almost all of it is the stored rows. Keeping the integers in the tuple and only the text in the row does not remove
the miss on the row, but removes two of the three gathers. Bound, from the variant that reads only the text plus the
cost of the two integers: about 890 ms with 1 thread (-28 %) and 94 ms with 16 (-24 %).

A dictionary code for the brand would reach -75 % (311 ms), but that is the open part of idea 17, not a new idea.

- Affects: `dense_three_columns`; TPC-H joins with both integers and text from the build side were not counted, and all
  of DuckDB's row format is 3.0 % of TPC-H.
- Change: the tuple holds a row number and the packed integers (here 21 and 23 bits) instead of a row address.
- Chance medium, effort medium to high.
- Rule: `dense_three_columns` at least 15 % faster with 1 and 16 threads over three layouts, no other shape and no TPC-H
  query more than 2 % slower.

## Tested here and dropped

- AVX-512 form of the bitmap lookup of the pushed filter (4.5 to 6 % of TPC-H cycles, 29 % of query 17 among these
  lookups): 2.5 times slower than DuckDB's scalar loop in a microbenchmark (`lookup.csv`: 2.46 against 0.95 ns per key
  with 2 million possible keys), because of the gathers. Both count the same keys. The microbenchmark (not committed,
  it does not pass the lint gate) calls on one pinned core, with 2048 random 64-bit keys each: the loop of
  `LookupKeys` in `table_filter_prefix_range_function.cpp`, and a loop that gathers 8 bitmap words (`vpgatherqq`),
  tests their bits and writes the passing positions with `vpcompressd`; `-O3 -march=x86-64-v2`, the second function
  with AVX-512F and VL.
- Choosing per join whether to send the bitmap: without any bitmap, TPC-H takes 13 % more with 1 thread and 9 % more
  with 16. The better of both for every query gains 0.3 % and 0.5 %, within the noise (`nofilter-summary.txt`).
