# E082: compile the extension with a recorded execution profile

Status: open. The expectation was written before the measurement (2026-12-26).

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
