# E129: build columns as dictionary vectors (idea 80), count and bound

Status: count done, bound not yet timed.

## Question

E128: TPC-DS queries 99, 62, 22, 2, 59, 57 and 47 are slower with our join than with DuckDB's. The suspected cause is
that DuckDB's perfect hash join returns build columns as dictionary vectors and ours copies every value into a flat
vector. Does returning dictionary vectors remove the losses, and does it cost something elsewhere?

A dictionary needs no unique keys: the payload of a build tuple only has to name its build row, and the columns of the
build side have to live as long as the join.

## Count (before any timing, `raw/count.csv`)

`raw/count.patch` on main (E125, E127): per join the build columns, build rows, distinct keys and matches; the consumer
from `EXPLAIN (ANALYZE, FORMAT json)`. TPC-DS SF 10, TPC-H SF 10 and the ten shapes, 16 threads (`raw/count.sh`).

535 joins run in our operator (479 in TPC-DS, 46 in TPC-H, 10 in the shapes), 19 of them semi joins without build
columns. 292 inner joins return a build column that is not the key; 85 of these have build keys that are not unique.
Returned build columns: 276 `VARCHAR`, 227 `BIGINT`, 142 `DECIMAL`, 70 others.

| Rule | Build rows at most | Joins | Queries TPC-DS / TPC-H / shapes |
|---|---:|---:|---|
| (a) text columns | 2,048 | 67 | 38 / 6 / 0 |
| (a) text columns | 20,000 | 84 | 40 / 7 / 0 |
| (a) text columns | 1,048,576 | 133 | 62 / 8 / 0 |
| (a) text columns | any | 136 | 62 / 9 / 2 |
| (b) all build columns | 2,048 | 126 | 56 / 8 / 0 |
| (b) all build columns | 20,000 | 163 | 63 / 10 / 0 |
| (b) all build columns | 1,048,576 | 270 | 86 / 12 / 0 |
| (b) all build columns | any | 291 | 86 / 14 / 10 |

The first consumer above the join (projections, filters and further joins on their probe side skipped), for the 137
joins with a text column (one of them has only the key): 76 `HASH_GROUP_BY`, 32 the build side of our join, 8 the build
side of DuckDB's join, 8 `CTE`, 5 `TOP_N`, 3 `UNION`, 3 `UNGROUPED_AGGREGATE`, 1 `NESTED_LOOP_JOIN`, 1
`PERFECT_HASH_GROUP_BY`.

Limits of DuckDB 2.0.1 for using a dictionary (read from its source):

- `VectorOperations::Hash` and `CombineHash` compute the hashes of a `VARCHAR` dictionary once per dictionary, of any
  size, with or without an id. This serves groupings by several columns.
- `GroupedAggregateHashTable::TryAddDictionaryGroups` (one group column only): with an id, dictionaries below 20,000
  entries; without an id, only if the dictionary is at most half as large as the chunk.
- A function with one dictionary argument (`ExecuteFunctionState::TryExecuteDictionaryExpression`): only with an id and
  below 20,000 entries; above 2,048 entries also only if the first chunk is more than half full.
- A caching operator keeps a dictionary across chunks only if it is a global one; other dictionaries are flattened.

## Design of the throwaway (`raw/throwaway-a.patch`)

- Decided in `Finalize`, when the build rows are known, so the planner and the build are unchanged. Up to 1,048,576
  build rows (the largest build of DuckDB's perfect hash join).
- One entry per build row, as a global dictionary with an id (`CreateReusableGlobalDictionary`), filled once.
- The payload of every build tuple becomes the ordinal of its row, above the packed values of E125 if there are any.
  Columns that stay flat find their row through a list of row addresses by ordinal.
- A: the `VARCHAR` columns of the build side leave as dictionaries; other columns as before.
- B: every build column that is not nested leaves as a dictionary, also the values of the tuples.
- The dictionaries are filled by one thread.
- Baseline `packed11`, with its copy `packed11-control` beside it.

## Checks before timing

- A trace line (`DSE_E129_TRACE`) shows in which queries a dictionary is built.
- `compare_joins.sh`: 0 failures.
- All TPC-DS and TPC-H queries give the results of `packed11` with 1 and 16 threads (TPC-DS query 39 differs in the last
  digits of a floating-point column, also in DuckDB alone).

## Timing and go rule

`research/run_gate.sh` in mode `each`, 1 and 16 threads: all queries that build a dictionary, the ten shapes, and for the
queries 99, 62, 22, 2, 59, 57, 47 also DuckDB (the binary of the baseline with both replacements off, as in E128). Peak
memory of the affected queries. Ratios and 95 % intervals from `bench/query_gate.cpp`.

GO if with 1 thread the queries 99, 62 and 22 each lose at least half of their excess over DuckDB, and no query of
TPC-DS or TPC-H and no shape gets slower by more than 2 % (an upper limit of the interval above that is "open" and gets
more rounds), or if a rule that is stated from properties of the data, not from query names, such as "text only" or "at
most N build rows", removes those losses.

## Expectation

- A removes more than half of the excess of queries 99 and 62 (three dictionaries of 10 to 42 entries below a grouping
  by three columns) and of query 22 (four columns of 102,000 items; only the cached hashes help at this size).
- Queries 2 and 59 gain less: their texts are compared in `CASE` expressions, and it is not clear that a comparison runs
  on the dictionary only.
- Possible losses: joins with many build rows and few matches (the whole build side is gathered), and consumers that
  flatten the dictionary again (a build side of a join), where the selection is one more step.
- B gains nothing over A in the target queries and risks more, because integers of the tuple get one more indirection.
