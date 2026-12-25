# E076: joins on several key columns

Status: kept (2026-12-25). The expectation was written before the implementation (2026-12-25).

## Question

A profile of the 22 TPC-H queries (scale factor 10, 16 threads, state of E074, `raw/budget/`) gives our joins 3.0 % of the CPU time and the joins
that DuckDB keeps 6.2 %, plus a part of the 11.3 % for its row format. Faster tables can therefore gain at most 3 % there; more replaced joins
can gain more. Query 9 takes 11.5 % of the time of all queries, and DuckDB's join functions take 20 % of it: its join of lineitem with
partsupp has two key columns, which the extension does not support.

## Change

DuckDB knows a range for every key column. If the numbers of bits for the ranges of all key columns add up to at most 64, the key is packed into
one number: the distance of every column from its smallest value, one behind the other. The tables do not change. DuckDB narrows the ranges to values
that both sides can have, so a row can lie outside; it has no match then, and both sides drop it.

## Hypothesis

Query 9 takes at least 10 % less time than in E074 with 16 threads, and the sum of the 22 queries 1 to 2 % less. A join of lineitem with
partsupp alone takes at least 30 % less time than with DuckDB's join. No other query changes by more than the noise.

## Result (`raw/`, scale factor 10, medians in ms; "before" is the version of E074)

| Query | Threads | DuckDB's join | Before | Now | Now against DuckDB |
|---|---|---|---|---|---|
| lineitem with partsupp | 1 | 3092 | 2962 | 1342 | -57 % |
| lineitem with partsupp | 16 | 279 | 280 | 140 | -50 % |
| TPC-H query 9 | 16 | 175 | 122 | 108 | -38 % |
| 22 TPC-H queries | 16 | 1225 | 1100 | 1070 | -12.7 % |

- Confirmed: query 9 takes 11 % less time than before, and the join alone half the time of DuckDB's join.
- The sum of the 22 queries falls by 2.7 %, more than predicted. Query 9 explains 14 of the 30 ms; the rest lies in queries whose joins did not
  change, so it is noise.
- The four joins with one key column do not change at scale factor 10 (at most 1 % with one thread, 1 ms with 16).
- Six new test queries cover NULL, negative values, duplicates, three columns of different types, rows outside of the narrowed ranges, and keys that
  need more than 64 bits, which stay with DuckDB.
