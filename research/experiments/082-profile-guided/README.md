# E082: compile the extension with a recorded execution profile

Status: rejected (2026-12-26). The expectation was written before the measurement.

## Question

GCC can use counts of a real run to order branches, choose what to inline and decide which loops to unroll (`-fprofile-use`). Does this make our joins
faster?

## Setup

Only the files of the extension and of `src/` get the profile, DuckDB itself is unchanged. The training runs the 22 TPC-H queries once at scale factor 1
with 16 threads. The measurement uses scale factor 10 and the join shapes with sparse keys, which the training does not contain. Both versions come from
the source of E081, with its aggregation switched off.

## Hypothesis

- TPC-H with 16 threads: at most 1 % less time, because our code takes 8.5 % of the CPU time.
- Joins alone with one thread: 0 to 5 % less time. Shapes that the training does not contain can get slower, because GCC optimizes code without counts
  for size.
- The build becomes more complicated (two builds and a training run), so it is kept only if the joins alone gain at least 3 % and no shape loses more than
  the variation between the rounds.

## Result

Scale factor 10, median time in ms.

| Query | Threads | DuckDB | without profile | with profile | change |
|---|---|---|---|---|---|
| part and lineitem | 1 | 2107 | 229 | 221 | -3 % |
| orders and lineitem | 1 | 1772 | 345 | 341 | -1 % |
| three columns, dense keys | 1 | 2917 | 1262 | 1130 | -10 % |
| sparse unique keys, one column | 1 | 1551 | 564 | 724 | +28 % |
| the same with NULL | 1 | 1552 | 532 | 718 | +35 % |
| 10 % of the probes match, sparse keys | 1 | 1349 | 657 | 820 | +25 % |
| text column, sparse keys | 1 | 1952 | 992 | 1140 | +15 % |
| all 22 TPC-H queries | 16 | 1224 | 1041 | 1039 | -0.2 % |

- Joins like those of the training gain 1 to 3 %, and TPC-H as a whole does not change.
- Four of the five shapes with sparse unique keys lose 15 to 35 %, the fifth (three columns) 6 %. The training contains hardly any joins of this kind, so GCC optimizes their code for size.
  This is the loss that the expectation named as a risk, only larger.
- By the rule above, the change is rejected. A training with sparse joins would probably avoid the loss, but the gain of 1 to 3 % is too small for a build with
  two steps and a training that has to contain every kind of join.
- Tests: the comparisons with DuckDB's results show no difference.
- A first run was discarded: the instrumented build failed to link, so that the second build had no counts. `run.sh` now stops in this case.

Raw data: `raw/`.
