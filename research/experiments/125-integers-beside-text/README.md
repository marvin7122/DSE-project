# E125: integers stay in the tuple beside the stored row (idea 70)

Status: implemented, checked and bounded; waits for review. No rules and no verdict yet.

## Question

E123 found that `dense_three_columns` takes 25 % less time if its two integer build columns stay in the tuple and only
the text comes from DuckDB's stored row. What is the smallest implementation that keeps this gain without a way that
ends a query or changes the plan while it runs?

## Design (written before the code)

- Inner joins of `physical_unchained_join` whose build columns include an integer that can be packed (E096) and a
  column that does not fit into a payload. Other joins stay as before.
- The payload holds the packed integers below the number of the row: a segment of up to 2048 rows that follow each
  other in memory, and the place in it. Every segment holds at least one row, so the numbers of a build side of at most
  `n` rows are below `n * 2048`, whatever the layout of DuckDB's blocks.
- `n` is a guaranteed bound that the planner derives: the `max_cardinality` of a table scan
  (`TableScanCardinality`: all rows of the table and the ones that the transaction added), through filters and
  projections, which add no row. Every other operator gives no bound, and so does a statement that changes a table. `NodeStatistics::max_cardinality` itself cannot be read at physical planning: DuckDB
  2.0.1 uses it while it propagates statistics and keeps only the estimate on the operators.
- The path is taken only if the bits of the integers and of the numbers for `n` rows fit into 64.
- It can only pay if the stored rows do not stay in the cache. A smallest estimated number of build rows is derived
  from a microbenchmark on shapes, not from TPC-H.
- There is no way out at `Finalize`: the columns are fixed by the planner.

## Is the bound still a bound when the plan runs?

- Prepared statements (SQL `PREPARE` and the C++ `Prepare`, which wraps the statement in one): DuckDB 2.0.1 sets
  `always_require_rebind` for a prepared plan that reads a table (`optimizer.cpp`, `ContainsDataSource`), so every
  execution plans again.
- Rows of the own transaction that are not committed: `TableScanCardinality` adds them (`local_storage.AddedRows`).
- Rows that another connection commits: a statement is planned and run in one transaction, which does not see rows
  that were committed after its snapshot. `GetTotalRows` may count them, which only makes the bound larger
  (`raw/snapshot.cpp.txt`).
- A statement that adds rows while it runs: no bound if any operator of the plan is an insert, update, delete or merge.
- Deleted rows: `GetTotalRows` still counts them, so they only make the bound larger.
- Segments: a segment is opened only to number a row, which gets its place 0, so every segment holds at least one
  row. A build side of `n` rows therefore opens at most `n` segments for any number of threads, also if every thread
  leaves its last segment unfinished or no two rows follow each other. The largest number is below `n * 2048`.
- If the bound were wrong, `Sink` throws `InvalidInputException` for the first number that does not fit, in release
  builds too. No statement is known that reaches it.

`test/changes.txt` has a prepared statement and uncommitted rows that need one more bit than the plan before them.

## Which joins take the path

With the final binary, of the ten shapes and the 22 TPC-H queries only `dense_three_columns` has a join on the new
path. Also without the smallest number of build rows, no TPC-H query has one. So it is not the criterion that excludes
the joins E123 counted there, but the rest of the rule, mostly the missing bound for a build side that is not a filtered
scan (not checked join by join).

## Smallest number of build rows (`raw/micro.sh`, `raw/micro/`)

Build tables of 1000 to 8 million rows with two `INTEGER` columns and a short text, 16 million probe rows with random
keys, a query that reads one or two of the integers, a binary without the criterion against `packed10`, 5 alternating
starts. Median of the ratios at 1 thread:

| Build rows | 1000 | 10,000 | 30,000 | 100,000 | 300,000 | 1,000,000 | 3,000,000 | 8,000,000 |
|---|---|---|---|---|---|---|---|---|
| two integers | 0.982 | 0.929 | 0.907 | 0.907 | 0.911 | 0.757 | 0.840 | 0.997 |
| one integer | 1.049 | 1.028 | 0.996 | 1.004 | 1.005 | 0.871 | 0.923 | 0.989 |

With 16 threads the small sizes are too noisy to say anything (single ratios from 0.66 to 1.28); from 1 million rows
the medians are between 0.83 and 0.99. One integer loses 3 to 5 % up to 10,000 rows and is neutral from 30,000 rows.
The join therefore takes the path from an estimate of 32,768 build rows, where rows of about 32 bytes no longer fit into
the second-level cache of 1 MiB. Why the gain is gone again at 8 million rows was not examined.

## Checks

- Daily gate on the build server: includes, format, debug build with sanitizers, 181 of 181 tests.
- `compare_joins.sh`: 534 ok, 0 failed, with the cases of `beside_rows.txt` and the three new ones of `changes.txt`.
- Deliberate faults, each caught (`raw/mutate.py`, `raw/faults.sh`):

| Fault | Caught by |
|---|---|
| wrong mask for the place in a segment | two unit tests; 40 failed comparisons |
| a segment is kept although the next row does not follow in memory | two unit tests |
| the width condition allows one bit too many | one unit test |
| the row number overlaps the packed values by one bit | three unit tests |
| a statement that writes gets a row bound | `change-own_insert_row_number` (1,1 joins instead of 0,0) |

The first two versions of that last case did not catch the fault: their plans never had the new path.

Not run: ASan+UBSan and TSan of the extension, the per-query gate, peak memory, layouts.

## Bound (`raw/bound.sh`, `raw/bound/`)

Final binary against `packed10`, 7 alternating starts of one cold and 3 warm executions; median ratio of the paired
starts (smallest, largest):

| Query | 1 thread | 16 threads |
|---|---|---|
| `dense_three_columns` | 0.760 (0.753, 0.766) | 0.751 (0.736, 0.774) |
| `sparse_three_columns` | 1.000 (0.997, 1.012) | 0.998 (0.938, 1.060) |
| Q2, Q5, Q7, Q9, Q10, Q16, Q18, Q21 (same plans) | 0.987 to 1.012 | 0.992 to 1.041 |

`dense_three_columns` takes 22.5 % fewer cycles at 1 thread (23 % at 16) with 1.6 % (1.1 %) fewer instructions. The
largest median of an unchanged plan is Q5 with 16 threads, 1.041 (0.951, 1.123).

The source was then restructured for the lint (one optional `NumberedRows`, two helper functions). The binary of the
committed source repeated the comparisons (534 ok), the unit tests with their four faults, and the first two rows of the
bound (`raw/bound-final/`): `dense_three_columns` 0.760 (0.754, 0.765) at 1 thread and 0.752 (0.730, 0.764) at 16,
`sparse_three_columns` 1.001 (0.987, 1.002) and 1.018 (0.995, 1.045). The path counts, the microbenchmark and the other
queries of the bound are from the binaries before it, whose plans are the same.
