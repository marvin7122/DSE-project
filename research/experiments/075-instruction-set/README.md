# E075: newer instruction set for the extension and for DuckDB

Status: answered, x86-64-v3 stays (2026-12-25). The expectation was written before the measurement (2026-12-25).

## Question

The extension is compiled for x86-64-v3 (AVX2), but DuckDB for the first x86-64 processors, as in its releases. The server supports AVX-512.

1. Do the tables gain from AVX-512 without a change of the code, through the compiler alone?
2. How much of the lead over DuckDB's join comes from the instruction set and not from the tables?

## Versions

- `final`: extension for x86-64-v3, DuckDB for x86-64 (the state of E074).
- `v4`: extension with `-march=x86-64-v4 -mtune=znver4`, DuckDB as before.
- `native`: extension and DuckDB with `-march=native`.

## Hypothesis

1. `v4` makes the single joins 0 to 10 % faster: the loops over the lists of matches have dependent positions, which the compiler cannot
   turn into vector code. The bucket table gains most, because its comparison of all places has a fixed length.
2. With `native`, DuckDB's own join gets at most 10 % faster, since it mostly waits for memory. The lead over DuckDB's join changes by at
   most 5 percentage points.

## Result (`raw/`, medians in ms)

| Query | Data | Threads | DuckDB's join: `final` | `native` | Extension: `final` | `v4` | `native` | Lead: `final` | `native` |
|---|---|---|---|---|---|---|---|---|---|
| customer-orders | SF 10 | 1 | 514 | 508 | 68 | 68 | 67 | -87 % | -87 % |
| part-lineitem | SF 10 | 1 | 2106 | 2066 | 231 | 231 | 228 | -89 % | -89 % |
| orders-lineitem | SF 10 | 1 | 1758 | 1785 | 346 | 343 | 341 | -80 % | -81 % |
| filtered orders-lineitem | SF 10 | 1 | 1067 | 1021 | 346 | 344 | 345 | -68 % | -66 % |
| customer-orders | SF 10 | 16 | 49 | 49 | 12 | 12 | 11 | -76 % | -78 % |
| part-lineitem | SF 10 | 16 | 164 | 163 | 24 | 25 | 24 | -85 % | -85 % |
| orders-lineitem | SF 10 | 16 | 174 | 177 | 56 | 55 | 55 | -68 % | -69 % |
| filtered orders-lineitem | SF 10 | 16 | 104 | 108 | 45 | 45 | 46 | -57 % | -57 % |
| 22 TPC-H queries | SF 10 | 16 | 1207 | 1226 | 1076 | 1118 | 1092 | -10.9 % | -10.9 % |

1. AVX-512 through the compiler alone brings nothing: single joins at scale factor 10 change by -2 to +4 % (1 ms of 24), and the join shapes
   show no direction. The hypothesis allowed 0 to 10 %, the result is its lower end. The bucket table does not gain most.
2. Confirmed: the lead over DuckDB's join does not come from the instruction set. With DuckDB compiled for the server, it changes by at most 2
   percentage points at scale factor 10. DuckDB's own joins there change by -4 to +4 %.

The sums of TPC-H differ by up to 4 % between the versions, and so do the ones with DuckDB's join (1207 to 1241 ms), so these differences are noise.
Rejected because it brings nothing and would exclude processors without AVX-512. Vector code written by hand is a separate question.
