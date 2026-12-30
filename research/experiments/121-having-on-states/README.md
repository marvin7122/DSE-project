# E121: conditions on a finalized aggregate state move into the dense aggregation

**Stopped at the bound on 2026-12-30: query 18 gets 5.1 % faster with 1 thread, more than 8 % was asked for. No rules
were committed and nothing else was measured.** The question why E112's throwaway gave 11.6 % is E122.

E118 moved conditions of `HAVING` into the dense aggregation and did nothing for TPC-H query 18, whose filter compares
`finalize(state)`. This experiment reads that shape.

## What DuckDB 2.0.1 does

- `AggregateReuseOptimizer` (`src/optimizer/aggregate_reuse.cpp`, after the join order, before the optimizers of the
  extensions): a `sum` above a semi join that equals an aggregate of the subquery (`TryReuseSemiAggregate`) is not
  computed twice. The inner aggregate exports its state (`ExportAggregateFunction::Bind`), the semi join becomes an inner
  join, the state is passed up and combined with `combine_aggr`, and `FinalizeAggregateConsumers` wraps each reference to
  the column in the projections and filters in between with `finalize`.
- The exported state of `sum` has the type of the C++ state's value (`SumState<T>`, `OptionalStateType<T>`): one integer,
  NULL if the sum has no value. That of `count` is one `BIGINT`.
- The dense aggregation takes the exported aggregate as any other: it accepts it if the state is a 128-bit integer (`sum`)
  or a 64-bit one (`count`), and writes that integer or NULL, which is the state.

## Is `finalize(state)` the value that the aggregation tests?

`AggregateStateFinalize` (`src/function/scalar/system/aggregate_export.cpp`) reads the state, runs the aggregate's own
finalize and returns NULL where the state is NULL. For what the dense aggregation computes:

| Aggregate | State | Finalize returns | Type of the result |
|---|---|---|---|
| `sum` of integers in 32 or 64 bits | `HUGEINT` or NULL | the same integer, or NULL | `HUGEINT` |
| `sum` of `DECIMAL(p,s)` in 32 or 64 bits | `HUGEINT` or NULL | the same integer, or NULL; throws from 38 digits | `DECIMAL(38,s)` |
| `count(x)`, `count(*)` | `BIGINT` | the same integer | `BIGINT` |

- The 38 digits are out of reach: fewer than 2^63 values of less than 2^63 each are below 8.6 * 10^37.
- Empty groups do not exist: a group has at least one row. A sum of only NULLs is NULL, and a comparison with NULL is not
  true, so the group is dropped, as `meets_condition` does.
- The scale of the integer is that of the argument, which is that of the result, so the constant of the comparison, which
  has the type of `finalize`, is compared with the same unit.
- `sum_no_overflow` exports a 64-bit state for a 128-bit result. The aggregation does not replace it (it asks for a 128-bit
  result), and the new code does not look through a `finalize` whose state has another width than its result.
- Above the filter nothing changes: the groups that pass are written as before, with the same state, and the other ones are
  those the filter drops.

So the condition moves if the compared side is `finalize(column)` of a state of the same width, and the column is a result
of the aggregation. Everything else stays with DuckDB.

## Change

`find_finalized_state` (in the measured build still `find_state_column`, which returned a reference) in
`group_conditions.cpp`, called by `find_condition`. The source is not published. Three queries of the shape of query 18 in
`having.txt` (`sum`, `count`, a `sum` that can be NULL), and the table `state_keys` for the last.

## Rules

E118's, unchanged. They are committed only after a throwaway bound of query 18 at SF10 with 1 thread is clearly above 8 %,
and after its plan shows that the condition moved.

## Bound (2026-12-30): below 8 %, no rules committed, nothing further timed

One build, against `packed8`, query 18 at SF10 with 1 thread, 7 alternating starts of 3 warm executions each
(`raw/q18-bound.csv`): 0.491 s against 0.466 s, median of the paired ratios 0.949 (range 0.947 to 0.955), that is 5.1 %
faster. Rule 1 of E118 asks for 8 %.

- The condition moved: `Group Conditions: 1` in the plan of query 18 at SF 0.1 and SF10.
- `having.txt` with the three new queries: 68 ok, 0 failures.
- The quiet check passed (processors idle), but the load average was still 7 from the measurement before.

Not done:

- Layouts 2 and 3, the gate, the shapes, memory, query 18 with 16 threads.
- The two new deliberate faults (`raw/fault_switches.py`, `state_not_read` and `state_bound_lowered`): never built or
  run. The script patches the source as measured, not the form after the lint fix.
- The other comparisons with DuckDB, sanitizers, daily gate.

E112's throwaway gave 11.6 % with a test written into `collect_groups`. Why the change gives less is the question of E122.
