# E107: keys that the bucket table does not have

Status: part 1 (count and bound), no design. The question, the cases and the rule were committed before the first time measurement.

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

Measured with 500,000 build rows and 32 million probe rows of which 3.2 million match (`raw/natural.txt`):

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
