# E078: semi and anti joins that return the build side

Status: kept (2026-12-25). The expectation was written before the implementation (2026-12-25).

## Question

TPC-H query 21 is the only query that stays slower than with DuckDB's join (E074). In its profile (`../077-semi-join/raw/profiles/`), one join takes
613 of 1975 ms CPU time: a right anti join, which returns the build rows without a match. 38 million rows of lineitem look for the order of 1.5
million build rows, with a second condition: the supplier must be a different one. DuckDB computes this join itself, and also the right semi joins
of query 21 (38 ms) and query 4 (97 of 845 ms).

## Change

A new operator for `RIGHT_SEMI` and `RIGHT_ANTI` with one integer key and at most one condition `<>` or `IS DISTINCT FROM`. The table maps the key to
the position of the build row. A probe row marks every build row that it matches. After the probe side has finished, the operator returns the build
rows with a mark (semi) or without (anti). The table is chosen from the keys as in E067 and E072. 3 of 4 probe rows or more have no match in query
21, so most probes should end at the bitmap of the dense table.

## Hypothesis

With 16 threads and scale factor 10, query 21 takes 25 to 40 % less time and query 4 at least 5 % less. Both are then faster than with DuckDB's join.

## Result (`raw/`, scale factor 10, 16 threads, medians in ms; "before" is the version of E077)

| Query | DuckDB's join | Before | Now | Now against before | Now against DuckDB |
|---|---|---|---|---|---|
| TPC-H query 4 | 45 | 43 | 29 | -33 % | -36 % |
| TPC-H query 21 | 90 | 91 | 77 | -15 % | -14 % |
| 22 TPC-H queries | 1214 | 1071 | 1028 | -4.0 % | -15.3 % |

- Both queries are now faster than with DuckDB's join, as predicted.
- Query 4 gains far more than the predicted 5 %. Query 21 gains 15 % instead of 25 to 40 %. The reason is not examined.
- Noise: query 6 has no join, but its median differs by 3 ms (23 %) between the two versions. Differences of a few ms in the short queries
  therefore say nothing about the change.
- The 4 % more time for two inner joins in E077 did not appear again: 347 ms with one thread, against 345 and 346 ms in E076. It was noise.

## Checks

`raw/build-and-plan-check.txt`: 194 comparisons without a difference, and no join of DuckDB left in queries 4 and 21.

`raw/sanitizers.txt`: the same 194 comparisons with AddressSanitizer and UndefinedBehaviorSanitizer, and with ThreadSanitizer, without a
report. The control of the ThreadSanitizer run reports races, as it must.

The first versions passed all comparisons although they replaced no right anti join, because the new tests accepted any number of replaced joins. The
tests of this experiment now demand exactly one. Three reasons kept the joins out: result columns with text, a key that can be NULL with
`IS NOT DISTINCT FROM`, and the order of the two conditions, which DuckDB changes only after the optimizer.
