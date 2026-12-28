# E114: a filter per key column for joins with several key columns

Idea 68 of E112. Question, expectations and rules, written and committed before the first timing.

## Question

For a join with several equality conditions, neither DuckDB nor the extension sent a bitmap or a Bloom filter to the
scan of the probe side. Does one filter per key column make the TPC-H queries with such a join faster, without costs
elsewhere?

## Change

`scan_filters.cpp` uses the path of the one-column case for every key column: a bitmap of the range or a Bloom filter,
by the same rules and with DuckDB's selectivity threshold. A join with several key columns gets no filter for a column
whose different build values are more than the threshold (0.5) of their range. One-column joins behave as before. No
probe loop changes; the join operator's translation unit changes, so instructions per case are counted before timing.

## Expectations

From the query rewrite of E112, which includes the cost of an extra semi join: query 9 about 7 % faster with 1 thread
and 10 % with 16, query 20 about 14 % and 10 %. Query 5 does not gain (its scan of `lineitem` is already filtered on the
order key). Other queries and the shapes (no join with several key columns) do not change. Memory: a bitmap of at most
a few megabytes per column, so no visible change.

## Rules

1. Queries 9 and 20 each at least 5 % faster than packed6 with 1 thread in the median over three code layouts, and
   neither slower than the control with 16 threads.
2. No other TPC-H query more than 2 % slower than the control with 1 thread or 3 % with 16; if a query's own control
   spread is larger than that, repeat with more rounds before judging, and say so. TPC-H total not above 1.00 with either
   thread count. Query 5 is the known risk: report it by name.
3. No shape more than 1.5 % (1 thread) or 3 % (16 threads) slower.
4. Peak memory of queries 9 and 20 at most 4 % higher.
5. Results equal: the 368 comparisons of the extension (and the new ones) under ASan and UBSan with 0 failures,
   ThreadSanitizer 0 reports with a control that does report, the daily gate and the linter clean.

All hold: kept. Otherwise rejected. No rule or verdict changes afterwards.

## Order

a) tests of the semantics (`duckdb_extension/test/filters.txt`), b) implementation and instruction counts, c) screen
with 1 layout and 3 rounds on queries 5, 9, 20 and the TPC-H total (stop if query 9 or 20 gains under 3 % with 1
thread), d) full measurement.

## Method

Baseline `packed6` (source of 8607213), control `packed6-control` (a copy of it). Code layouts 2 and 3 pad every
translation unit of the extension as in E104; the baseline is built with the same layouts. A value is the median of the
executions after the first of one start, then of the rounds; a ratio over three layouts is the median of the three.
The control spread of a query is how far `packed6-control` is from `packed6`. The build lock is held for one complete
round of all binaries.
