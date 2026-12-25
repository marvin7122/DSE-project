# E068: an unused bit pattern for NULL in the build tuple

Status: kept (2026-12-25). The expectation was written before the implementation.

## Question

If the build column in the tuple contains one NULL, every payload becomes the address of a value with a NULL flag, and the join is slower
than DuckDB's (193 against 160 ms, E064). Can the values stay in the tuple?

## Change

A column with n values uses at most n of the 2^64 payloads, so there is an unused one. If there is a NULL, the build looks for such a
payload and stores it for every NULL. The probe compares each payload with this marker.

## Hypothesis

With one NULL among 8 million build rows and 16 threads, the join takes at most 5 % longer than without NULL.

## Result (medians in ms, 16 threads, `../070-several-columns-in-tuple/raw/`, version "lean", 6 runs)

| 8 million sparse build keys | DuckDB's join | Address of a value with a flag (E064) | Marker |
|---|---|---|---|
| no NULL | 162 | 143 | 144 |
| one NULL | 164 | 193 | 146 |

Confirmed: one NULL costs 1 % (in a first run with 3 repetitions 6 %), and the join is now faster than DuckDB's in this case, too. The
column for E064 comes from the measurement of that experiment.
