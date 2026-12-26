# E081: aggregation on dense keys

Status: kept as an option that is off by default (2026-12-26). The expectation was written before the implementation.

## Question

In the profile of E078, query 18 takes 14.5 % of the CPU time of TPC-H. DuckDB's hash aggregation of 60 million rows of lineitem into 15 million orders
takes most of it: 38 % of the query is the search for groups, and rows and other aggregation code bring the total to about 75 %. The key has few gaps and
the rows are sorted by it. Does the idea of the dense table (E067), the key as a position, help here as well?

This is not a join. The operator therefore has its own setting, `unchained_aggregate`, which is off by default, and its effect is reported apart
from the joins.

## Change

An operator for `GROUP BY` with one integer key and only `sum` over integers or decimals, `count(column)` and `count(*)`, if DuckDB's statistics show at
most 4 possible keys per input row. Every possible key has a place in an array per aggregate; a bitmap marks the keys that exist. All threads add to the
same arrays with atomic operations. Rows with equal keys that follow each other are added up first. A sum has 128 bits: the low half, and the high half,
which is written only when the low half overflows.

Source: the concise array table of Barber et al., PVLDB 8(4), 2014, for the position; the rest follows from the profile.

## Hypothesis (scale factor 10, 16 threads)

- Query 18 takes 40 to 60 % less time.
- Query 13 (`count` per customer) takes 0 to 20 % less time: its keys come in random order, and its outer join stays with DuckDB.
- Query 15 changes by less than 10 %. The other queries do not use the operator and stay the same.
- The 22 queries together take 5 to 8 % less time.

## Result

Scale factor 10, median time in ms; both sides use the joins of this project. TPC-H has 3 rounds of 5 repetitions with 16 threads and one round of 3 with
one thread; the single aggregations have 3 rounds of 3. In the raw files, the column `unchained` stands for the setting `unchained_aggregate`.

| Query | 1 thread: DuckDB's aggregation | dense | change | 16 threads: DuckDB's aggregation | dense | change |
|---|---|---|---|---|---|---|
| lineitem by order (sorted, 15 million groups) | 1736 | 458 | -74 % | 123 | 57 | -54 % |
| lineitem by part (random order, 2 million groups) | 1483 | 376 | -75 % | 233 | 86 | -63 % |
| orders by customer (random order, 1 million groups) | 276 | 85 | -69 % | 41 | 19 | -54 % |
| TPC-H query 18 | 1933 | 537 | -72 % | 163 | 66 | -60 % |
| TPC-H query 13 | 1130 | 824 | -27 % | 124 | 90 | -27 % |
| TPC-H query 15 | 194 | 181 | -7 % | 24 | 19 | -21 % |
| all 22 TPC-H queries | 9906 | 8170 | -17.5 % | 1064 | 925 | -13.1 % |

- Query 18 is at the upper end of the expectation. Query 13 gains more than expected (0 to 20 %): it uses the operator twice, and random keys gain as much as
  sorted ones. Query 15 with 16 threads gains more than expected as well, but it takes only about 20 ms.
- The other queries do not use the operator. With 16 threads they vary by up to 9 % in both directions, because they take 8 to 100 ms and the timer shows
  whole milliseconds; with one thread by up to 2 %, except query 16 (-8 %, one round, not explained).
- The plan was checked for queries 13 (2 operators), 15 (1) and 18 (1).
- Tests: 286 comparisons with DuckDB's results without a difference, 24 of the queries only for aggregations, each with 1 and 8 threads. A first run stopped
  before the measurement, because three queries of the test expected the wrong number of operators in the plan; the results were equal in this run too.

## Limits

- DuckDB's memory limit does not cover the arrays. A `sum` reserves 16 bytes per possible key and a `count` as well; memory that is never written is not used.
- The operator needs the range of the key from DuckDB's statistics, 65'537 to 2^30 possible keys, and at most 4 of them per estimated input row. These limits
  were chosen by reasoning and not measured.

Raw data: `raw/`.
