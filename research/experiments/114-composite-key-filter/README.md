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

## Results

**Verdict: rejected, by rule 2 alone: query 4 with 16 threads is 1.037 against the control, the limit is 1.03.**

| Rule | Verdict | Measured |
|---|---|---|
| 1 | holds | 1 thread: query 9 0.788 (820 to 646 ms), query 20 0.765 (365 to 279 ms) of packed6; 16 threads against the control: 0.869 and 0.819 |
| 2 | **fails** | 1 thread: largest against the control is query 7 1.017. 16 threads: query 4 1.037. Totals 0.966 and 0.973 against the control. Query 5: 1.004 (1 thread), 0.941 (16) |
| 3 | holds | largest against the control: 1.007 (1 thread), 1.013 (16 threads) |
| 4 | holds | peak memory of queries 9 and 20 at most 1.001 of the baseline |
| 5 | holds | see "Results equal" below |

Query 4 has no join with several key columns. It takes about 27 ms and the timer counts whole milliseconds, so one step
is 3.7 %. Against packed6 its median is 1.000, but the rule compares with the control, and the control is equal to
packed6 for this query, so the clause for a repeat does not apply. The rule is not changed afterwards.

**Repeat of query 4, outside the rules** (`q4-repeat/`, 12 rounds, 16 threads, same seven binaries, only this query):
packed6 30.0 ms, control 30.0, the three layouts 32.0, 32.0 and 30.5; per layout against the baseline 1.067, 1.067 and
0.968, median 1.067. It does not take the excess away. It is not the judged measurement and changes no verdict. The
query executes the same number of instructions as before or fewer (`instructions.csv` 0.999, `instructions-final.csv`
0.970), so the difference is not more work; code layout or noise is likely, but this was not shown.

**How far the data resolves query 4** (added in the review, from the same files): the median per process start varies from
25 to 40 ms between the 12 rounds of the repeat, and from 26 to 40 ms for `packed6-control` alone, a copy of the
baseline. New against old (median of the three layout medians each) is 1.067 with a 95 % bootstrap interval of 0.92 to
1.13; the judged run gives 1.018, 0.93 to 1.17. The data neither shows nor excludes a loss of 3 %. This does not change
the verdict; a new experiment has to lower the spread first.

Screen (layout 1, 3 rounds, 1 thread): query 9 0.782, query 20 0.766, total 0.962.

The gain is larger than the bound of E112 (query 9 -6.8 %, query 20 -14 %): the bound was a query rewrite, which pays
for an extra semi join.

Instructions, counted before timing (`instructions*.csv`): query 9 0.85, query 20 0.91 to 0.92, shapes within 0.6 %
apart from noise. Query 19 (up to 1.07 in one run, noisy between repeats) runs DuckDB's own hash join with the same
filters in both binaries.

### Results equal

Under ASan and UBSan, on the final tests: 408 comparisons ok, 0 failures. ThreadSanitizer, also on the final tests: 408 ok, 0 reports, the
control with a removed lock gives 35 (`sanitizers-summary.txt`). Daily gate: 156 of 156 tests; linter clean.

## Reading

The idea does what E112 said it would and more; it is rejected on a few milliseconds of a short query that the change does
not target. A new experiment would need a rule that is committed beforehand and can resolve a 30 ms query, for example
a ratio limit that is never below one timer step, or a finer timer, and should find out why query 4 differs.

## Data

`tpch/`, `shapes/`, `screen/` (one CSV per binary, round and thread count), the `*-summary.txt` files
(`evaluate.py`, `evaluate-screen.py`), `memory.csv`, `instructions*`, and the scripts as run on the build host.
