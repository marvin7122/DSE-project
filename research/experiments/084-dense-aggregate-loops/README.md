# E084: aggregation on dense keys with simpler loops

Status: kept (2026-12-26). The expectation was written before the measurement.

## Question

In the profile after E081 (`raw/profile-before/`, both settings on), `PhysicalDenseAggregate::Sink` is the most expensive single function of the 22 TPC-H
queries, with 5.2 % of the CPU time. For every row it asks for the list of rows and for NULL, and it writes the current run to memory. Do separate loops
for plain columns help, as in E069 and E080?

## Change

- The search for runs and the sum have one loop for plain columns, one for columns with a list of rows and one for columns with NULL.
- The current run stays in registers until it ends.

## Hypothesis (scale factor 10)

- Query 18 with one thread: 5 to 15 % less time; with 16 threads 3 to 8 %, because memory accesses then take a larger part.
- lineitem by order alone: the same. lineitem by part: at most 5 %, because nearly every row is a run of its own and waits for main memory.
- Queries 13 and 15: at most 3 %. All others do not run this code.

## Result

Scale factor 10, 4 rounds of 3 repetitions, mean time in ms. "Before" is E081.

| Query | 1 thread: DuckDB's aggregation | before | after | change | 16 threads: DuckDB's aggregation | before | after | change |
|---|---|---|---|---|---|---|---|---|
| lineitem by order | 1742 | 456 | 411 | -10 % | 123 | 56.9 | 53.8 | -5 % |
| lineitem by part | 1503 | 374 | 350 | -6 % | 237 | 84.8 | 82.9 | -2 % |
| orders by customer | 268 | 85.5 | 79.4 | -7 % | 42 | 18.2 | 17.4 | -4 % |
| TPC-H query 18 | 1904 | 544 | 496 | -9 % | 164 | 68.7 | 65.0 | -5 % |
| TPC-H query 13 | 1134 | 827 | 816 | -1 % | 126 | 93.2 | 90.8 | -3 % |
| TPC-H query 15 | 196 | 181 | 182 | 0 % | 26 | 21.0 | 20.2 | -4 % |

- Query 18 lies inside of the expected range with both thread counts. lineitem by part gains slightly more than the expected 5 % with one thread.
- For queries 13 and 15 with 16 threads, the change is about as large as the timer's resolution of 1 ms allows to see.
- Tests: 286 comparisons with DuckDB's results without a difference, `make daily` 145 of 145.

## The 22 TPC-H queries against DuckDB alone

Scale factor 10, one common run on 2026-12-26 (`raw/tpch-total/`), sums of the medians in ms. DuckDB is the same binary with both settings off.

| Threads | DuckDB | our joins | change | our joins and aggregation | change |
|---|---|---|---|---|---|
| 1 | 11187 | 9841 | -12.0 % | 8151 | -27.1 % |
| 16 | 1217 | 1014 | -16.7 % | 896 | -26.4 % |

AddressSanitizer and UndefinedBehaviorSanitizer: 286 comparisons without a difference or a report. ThreadSanitizer: the same, and 21 reports in the control without
the lock.

Raw data: `raw/`. `raw/profile-before/` is the profile of all 22 queries with both settings on. It was recorded with the binary of the rejected E083, which is as
fast as E081.
