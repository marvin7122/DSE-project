# E107: keys that the bucket table does not have

Status: part 1 (count and bound) done, no design, source unchanged. **The rule says to go on to a design**, by both of its parts. The question, the cases
and the rule were committed before the first time measurement.

## Question

A probe of the bucket table for an absent key reads on until a bucket has a free place. The unchained table rejects most such keys by the Bloom filter in
its directory. E103 measured the difference with DuckDB's filter on the probe scan switched off. Do normal plans send such keys to the bucket table, and
what would the unchained table gain there?

## Step 1: what reaches the bucket tables of the shapes and of TPC-H

A build with counters (`raw/instrument.py`, `raw/count.sh`), default optimizers, 1 and 16 threads: probes, matches, buckets read per match and per miss,
and the fill level of every bucket table (`raw/count.txt`).

The bucket tables with probes (the counts of 16 threads are the same within 0.1 %; the other shapes and queries build none):

| join | tuple bytes | build rows | fill | probes | misses | buckets per match | buckets per miss |
|---|---|---|---|---|---|---|---|
| sparse_one_column, sparse_one_null, sparse_text | 16 | 8,000,000 | 0.48 | 32.0 M | 0 % | 1.04 | |
| sparse_three_columns | 32 | 8,000,000 | 0.48 | 32.0 M | 0 % | 1.16 | |
| sparse_ten_percent_match | 16 | 8,000,000 | 0.48 | 32.0 M | 75 % | 1.04 | 1.19 |
| TPC-H Q2, Q5, Q8 | 16 | 7,854 to 456,771 | 0.41 to 0.48 | up to 1.8 M | 0 % | 1.02 to 1.04 | |
| TPC-H Q9 | 16 | 435,128 | 0.42 | 60.0 M | 95 % | 1.03 | 1.11 |
| TPC-H Q17, Q18, Q21 | 16 | 624 to 135,716 | 0.50 to 0.62 | up to 0.3 M | 0 % | 1.05 to 1.12 | |
| TPC-H Q20 | 16 | 86,204 | 0.66 | 9.1 M | 99 % | 1.15 | 1.76 |

**This already meets the second half of the rule below:** TPC-H Q20 has more than a million probes, 99 % of them misses, which read 1.76 buckets. The
rule was written by the task before the count; the timing of step 3 is the bound and cannot take that back.

## Step 2: which normal plans have no filter on the probe scan

The same build on 16 constructs (`raw/natural.sh`, `raw/natural.txt`), together with DuckDB's `join_filter_pushdown_optimizer.cpp` and the extension's
`scan_filters.cpp`.

DuckDB sends no filter to the probe scan of LEFT, OUTER, ANTI, RIGHT_ANTI, MARK and SINGLE joins. The extension computes only INNER, SEMI, RIGHT_SEMI
and RIGHT_ANTI joins, so LEFT and ANTI joins that DuckDB does not turn around never reach the bucket table. For the others, a membership filter (bitmap
or Bloom filter) is sent only for a single key column and only if DuckDB's rule finds it worthwhile (not for a build side of more than 4.2 million rows
that has no filter of its own and more than a tenth of the probe side's estimate).

Measured with 500,000 build rows and 32 million probe rows of which 3.2 million match (500,000 for the table function; `raw/natural.txt`):

| plan | rows that reach the table |
|---|---|
| plain join; semi join; EXISTS (RIGHT_SEMI); probe side is an inner join | 3.3 M (filtered) |
| two key columns | 32 M |
| key computed by an expression in a subquery | 32 M |
| probe side is `GROUP BY` with the key as a group column | 32 M (the scan shows only the key range) |
| key is the result of an aggregate function | 32 M |
| probe side is a table function (`range`) | 32 M |
| probe side is a materialized CTE | 32 M |
| NOT EXISTS with the smaller table outside (RIGHT_ANTI) | 32 M |
| large build side (8,053,064 rows), plain join | 32 M |
| LEFT join; ANTI join | the table is not used |

A plan with a window function and one with a LEFT join below the join were also tried; DuckDB removed the window and turned the LEFT join into an inner
join, so both say nothing about these operators.

## Step 3: bound

`packed4` (baseline, the current source), `e107-control` (the same source, built now with the same toolchain) and `e107-unchained`, which builds the
unchained table wherever the current source builds the bucket table (`raw/variant.py`). No optimizer of DuckDB is switched off.

Cases (`raw/common.sh`, `raw/data.sh`): the two natural kinds of joins without a membership filter on the probe scan that need no special SQL.

- `large`: one key column and a build side of 8,053,064, 9,227,469 or 10,905,190 rows (fill level 0.48, 0.55, 0.65): more than 4.2 million rows and more
  than a tenth of the probe side, where DuckDB sends only the key range.
- `keys2`: two key columns and a build side of 503,316, 576,717 or 681,574 rows (the same fill levels): for several key columns, only key ranges are sent.

Each with one value column (narrow, 16 bytes per tuple) or three wide ones (32 bytes), a probe side of 32 million rows of which a tenth or a half match,
and 1 and 16 threads: 48 cases. The count build runs every case once first, to check the table that is built and the number of rows that reach it
(`raw/case-count.txt`).

## Rule (fixed before the first measurement)

One process per case and binary and round runs the query 6 times under `EXPLAIN (ANALYZE, FORMAT JSON)` and takes its `total_time`; the first execution is
not counted; 4 rounds, the order of the binaries rotated, each round under the build lock. The time of a case is the median of the 20 counted executions.

Go on to a design only if

1. in at least a third of the 48 cases the time of `e107-unchained` divided by that of `packed4` is at most 0.95 minus the difference of the control from 1
   in that case, or
2. step 1 finds a TPC-H bucket table with more than a million probes of which more than 20 % are misses, and those misses read more than 1.3 buckets on
   average.

Otherwise the idea is closed.

## Result of step 3

Times are in `raw/times.csv`, the table per case in `raw/result.txt` (from `raw/analyze.py`), the tables that were built in `raw/case-count.txt`. The
control is within 0.97 to 1.06 of the baseline.

**Rule 1 is met in 32 of 48 cases** (needed: 16). **Rule 2 is met by TPC-H Q20** (9.1 M probes, 99 % misses, 1.76 buckets per miss). Q9 does not meet it (95 %
misses, but 1.11 buckets).

### The fill levels of the cases are not all accepted by the baseline

The cases assumed that the baseline builds the bucket table up to a fill level of 0.65. For large builds this is wrong: the chain limit of 32 buckets
refuses wide tuples at 0.55 (8 million buckets), narrow tuples at 0.65 (4 million) and wide tuples at 0.65 (524,288 and 8 million). In 16 of the 48
cases the baseline therefore builds the unchained table after a failed attempt (15 refused in the count run; wide 9,227,469 rows with a tenth matching and 16
threads was accepted there and refused with half matching, so this size is at the limit, where the outcome depends on the insertion order). These cases
compare the cost of the failed attempt, not two ways to probe.

| cases | accepted by the baseline: count / yes by the rule / unchained over baseline, geometric mean (min to max) | refused |
|---|---|---|
| `keys2`, 16 to 32 MiB of buckets | 20 / 19 / 0.71 (0.49 to 0.94) | 4 / 0 / 0.98 |
| `large`, 256 MiB of buckets and more | 12 / 7 / 0.88 (0.56 to 1.20) | 12 / 6 / 0.90 |
| all | 32 / 26 / 0.77 (0.49 to 1.20) | 16 / 6 / 0.92 |

The rule is met without the refused cases too (26 of 32).

| accepted cases | tenth matches | half matches |
|---|---|---|
| `keys2`, narrow | 0.75 (6) | 0.78 (6) |
| `keys2`, wide | 0.57 (4) | 0.68 (4) |
| `large`, narrow | 0.89 (4) | 1.08 (4) |
| `large`, wide | 0.63 (2) | 0.79 (2) |

The unchained table is not better everywhere: for large narrow builds with half of the rows matching it is up to 20 % slower (8,053,064 rows, 16 threads).
Replacing the bucket table by the unchained table is therefore not the design.

### What the gain is not

The unchained table is already faster at a fill level of 0.48, where a miss reads only 1.20 buckets (narrow; 1.56 wide). Long chains are not the only
reason, then. A likely one, not measured here: the unchained table rejects a miss from its directory, which is much smaller than the buckets and more often
in the cache, while the bucket table reads at least one bucket for every miss.

## Outlook (not built): a byte per bucket for the keys that passed over it

Two tables keep, for a full group of places, what has gone past it, so that a search for an absent key can stop there:

- Boost's `unordered_flat_map` groups 15 places with 16 bytes of metadata, 15 reduced hashes and one overflow byte. An insertion that finds its group full
  sets bit `h % 8` of the byte and probes on; a search for an absent key stops at the first group whose bit for its own `h % 8` is clear
  ([`foa/core.hpp`](https://github.com/boostorg/unordered/blob/develop/include/boost/unordered/detail/foa/core.hpp)).
- F14 does not record hash classes. Each chunk of up to 14 places has an 8-bit **count** of the keys that would be in the chunk if there had been space,
  which saturates at 254; a search stops at a chunk whose count is 0, and erasing lowers the counts along the way
  ([`F14Table.h`](https://github.com/facebook/folly/blob/main/folly/container/detail/F14Table.h),
  [engineering post](https://engineering.fb.com/2019/04/25/developer-tools/f14/)).

For the bucket table the Boost form would fit: a separate array with one byte per bucket, written by the build and read only if the bucket is full. It
costs 1.6 % of the size of the buckets: 4 MiB for 256 MiB, or per build tuple 0.52, 0.38 and 0.33 bytes (narrow) and 1.04, 0.77 and 0.67 bytes (wide) at
fill levels of 0.48, 0.65 and 0.75. Simulated with random keys (`raw/overflow_byte.py`, `raw/overflow_byte.txt`):

| tuples | fill | misses that stop after one bucket, today | with the byte | of the misses that go on today, stopped | buckets per miss, today and with the byte |
|---|---|---|---|---|---|
| narrow | 0.48 | 86 % | 99 % | 93 % | 1.20 to 1.01 |
| narrow | 0.65 | 66 % | 96 % | 88 % | 1.71 to 1.07 |
| narrow | 0.75 | 51 % | 92 % | 83 % | 2.67 to 1.23 |
| wide | 0.48 | 70 % | 98 % | 94 % | 1.56 to 1.03 |
| wide | 0.65 | 50 % | 94 % | 89 % | 2.65 to 1.15 |
| wide | 0.75 | 37 % | 90 % | 84 % | 4.59 to 1.47 |

It saves the buckets after the first one, not the first one. So it cannot reach the unchained table where the table is much larger than the cache and a
miss already reads little more than one bucket; a design has to say what it expects there. It does not change the refusals either, which come from the chain
lengths of the keys that are present.
