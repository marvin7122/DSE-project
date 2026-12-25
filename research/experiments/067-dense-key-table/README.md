# E067: table without hashing for dense keys

Status: kept (2026-12-25). The expectation was written before the implementation.

## Question

At scale factor 1, DuckDB's array for dense keys beats the unchained table by a factor of 1.4 to 3.3. Can a table that uses the key as
an index win there, and also where DuckDB does not use its array: more than 1'048'576 possible keys, or duplicate keys?

## Change

This deviates from Birler et al. The design follows the concise array table (CAT) of Barber et al., "Memory-Efficient Hash Joins",
VLDB 2014. A bitmap has one bit per possible key between the smallest and the largest build key. Every 32 bits are stored next to the
number of set bits before them, so that one load and one `popcnt` give the rank of a key among the keys that occur. The payloads lie in
an array in the order of the ranks. If a key occurs more than once, a second array holds the first payload position of every rank. The
table stores no keys, needs no hash, and its bitmap has no false positives. The parallel build sets the bits with atomic operations and
does not partition the tuples.

With at most 32 possible keys per tuple, the bitmap takes at most 8 bytes per tuple, no more than the directory of the unchained table.
Larger ranges keep the unchained table.

## Hypothesis

- Scale factor 1: customer-orders and part-lineitem take at most as long as with DuckDB's array (+10 %) with 1 and 16 threads.
- Scale factor 10: all four single joins take at least 10 % less time than with the version of E064, with 1 and 16 threads.
- TPC-H at scale factor 10 with 16 threads: 2 to 6 % less than E064; queries 9 and 21 no longer slower than with DuckDB's join.
- Unique keys that are spread over 64 bits do not change, because they keep the unchained table.

## Result (`raw/`, medians in ms; "before" is the version of E064)

| Query | Data | Threads | DuckDB's join | Before | Now | Now against DuckDB |
|---|---|---|---|---|---|---|
| customer-orders | SF 1 | 1 | 8 | 21 | 11 | +38 % |
| part-lineitem | SF 1 | 1 | 25 | 81 | 41 | +64 % |
| orders-lineitem | SF 1 | 1 | 118 | 122 | 52 | -56 % |
| filtered orders-lineitem | SF 1 | 1 | 61 | 60 | 35 | -43 % |
| customer-orders | SF 1 | 16 | 4 | 6 | 4 | 0 % |
| part-lineitem | SF 1 | 16 | 7 | 11 | 7 | 0 % |
| orders-lineitem | SF 1 | 16 | 22 | 16 | 11 | -50 % |
| filtered orders-lineitem | SF 1 | 16 | 18 | 9 | 6 | -67 % |
| customer-orders | SF 10 | 1 | 514 | 316 | 110 | -79 % |
| part-lineitem | SF 10 | 1 | 2185 | 1362 | 411 | -81 % |
| orders-lineitem | SF 10 | 1 | 1783 | 1239 | 423 | -76 % |
| filtered orders-lineitem | SF 10 | 1 | 1110 | 864 | 399 | -64 % |
| customer-orders | SF 10 | 16 | 51 | 31 | 15 | -71 % |
| part-lineitem | SF 10 | 16 | 163 | 115 | 36 | -78 % |
| orders-lineitem | SF 10 | 16 | 173 | 161 | 65 | -62 % |
| filtered orders-lineitem | SF 10 | 16 | 103 | 92 | 52 | -49 % |
| 22 TPC-H queries | SF 10 | 16 | 1190 | 1143 | 1062 | -10.8 % |

- Confirmed: scale factor 10, all four joins (predicted at least 10 %, measured 43 to 70 %); TPC-H (-7.1 % against E064, predicted 2 to
  6 %); scale factor 1 with 16 threads.
- Refuted: scale factor 1 with one thread; customer-orders and part-lineitem take 38 and 64 % longer than with DuckDB's array. E069
  looks at the reason.
- Query 9 is now 27 % faster than with DuckDB's join. Query 21 is still slower (first two rounds: 98 against 88 ms).
