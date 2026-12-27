# E105: mark joins (idea 5), count only

Status: closed by the count, no code. Mark joins on integer keys are not built.

## Question

E098 ranked mark joins (`IN`, `NOT IN`, and `IN` or `EXISTS` under `OR`) second: q22 spends half of its operator time in them. Can a mark join of this project pass
the rule of E098 (q22 at least 10 % faster with 1 thread, or q20 and q22 together 5 %)?

## Method

Read from the data of E098 (`../098-fresh-bounds/raw/results/`; scale factor 10): the operator profile of one execution per query with 1 thread (operators, rows,
conditions) and the sampling profile (share of cycles per function, 8 executions per process, 16 and 1 threads). The column types are those of DuckDB's `dbgen`.
No new run was made.

## The mark joins of the 22 TPC-H queries

| Query | Condition | Key type | Build rows | Probe rows | Join, ms (1 thread) |
|---|---|---|---:|---:|---:|
| 16 | `ps_suppkey` `NOT IN` a subquery | `BIGINT` | 56 | 1.19 M | 5.2 |
| 16 | `p_size IN` 8 values | `INTEGER` | 8 | 1.86 M | 7.4 |
| 20 | `ps_partkey IN` a subquery | `BIGINT` | 21,551 | 8.00 M | 29.1 |
| 22 | `substring(c_phone, 1, 2) IN` 7 values | `VARCHAR` | 7 | 1.50 M | 40.8 |
| 22 | the same, in the subquery | `VARCHAR` | 7 | 1.36 M | 37.3 |
| 22 | `c_custkey IS NOT DISTINCT FROM c_custkey` (from `NOT EXISTS`) | `BIGINT` | 1.90 M | 191 k | 22.4 |

No TPC-H query has `IN` or `EXISTS` under `OR`. The base columns are declared `NOT NULL`; a mark join for `NOT IN` or `IS NOT DISTINCT FROM` still has to treat NULL.
The query times with 1 thread are 195 ms (q16), 367 ms (q20) and 204 ms (q22).

## Shares of the cycles

| Query | DuckDB's join functions, 16 / 1 threads | hashing of strings | `substring` (stays with any join) |
|---|---|---|---|
| 16 | 0.6 / 1.8 % | | |
| 20 | 4.6 / 5.0 % | | |
| 22 | 11.6 / 8.4 % | 7.7 / 7.9 % | 10.0 / 15.2 % |

The time of the join operator includes the evaluation of its key, here `substring`, so the operator times are not a bound. The samples are.

## Bound

With 1 thread and a join that costs nothing: q22 about -16 % if it takes string keys, about -8 % or less if it takes integer keys only, as the joins of this project
do; q20 and q22 together about -9 % and -6 %.

- q22 at least 10 %: not reachable with integer keys; with string keys only if the lookup costs very little.
- q20 and q22 together 5 %: with integer keys more than 80 % of DuckDB's join cycles would have to disappear, which is not realistic.

## Uncertainty

The shares are shares of all cycles of the process, including its start and the first read of the database file, so shares of the wall time of one query can differ.
The sample shares are attributed by function name. No join of DuckDB was replaced, so nothing here says how fast a mark join of this project would be.
