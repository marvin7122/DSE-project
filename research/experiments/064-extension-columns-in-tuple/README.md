# E064: output columns in the build tuple of the DuckDB extension

Status: kept (2026-12-25). Every expectation was written before its measurement.

## Question

The table of the extension stores the address of a row, and the output columns are read from that row, which costs a further access per
match. The paper stores the columns in the table. How much time could that save at most?

## Preliminary measurement

The same join with and without a sum over a build column, with DuckDB's join and with the unchained join. Without the column, neither join
reads the row, so the difference for the unchained join is the most that columns in the tuple can save.

Expectation: with 16 threads, the column takes at least 15 % of the time of the unchained join for unique keys (8 million build rows, 32
million probe rows) and for part-lineitem and orders-lineitem at scale factor 10. If it takes less than 5 %, the change is not worth it.

## Result of the preliminary measurement

The first run (`raw/column-cost-*`) was misleading: without the column, the extension still read the key from the row. After the
correction (E066, `../066-extension-key-from-probe-side/raw/column-keyprobe-16threads.csv`), the column takes 25 % of the time for unique keys, 31 % for
part-lineitem and 2 % for orders-lineitem. The expectation is confirmed for the first two and refuted for orders-lineitem, whose probe side is sorted
like its build side. The change is worth it.

## Change

If the output has exactly one build column besides the key, and its type has at most 8 bytes, the payload of the build tuple is the value.
The join then stores no rows. A NULL does not fit into the 64 bits: if there is one in the build side, the payloads are replaced at the
end of the build by the addresses of values with a NULL flag.

## Hypothesis (written before the measurement of the change)

- With 16 threads, unique keys and part-lineitem take at least 15 % less time and become faster than DuckDB's join.
- Orders-lineitem changes by less than 5 %.
- The sum of the 22 TPC-H queries at scale factor 10 with 16 threads falls by 1 to 4 %.

## Result (`raw/`, median in ms; "before" is the version of E066)

| Query with one build column | Threads | DuckDB's join | Before | Now | Now against DuckDB |
|---|---|---|---|---|---|
| unique keys | 16 | 161 | 186 | 143 | -11 % |
| customer-orders, SF 10 | 16 | 48 | 41 | 30 | -37 % |
| part-lineitem, SF 10 | 16 | 164 | 165 | 115 | -30 % |
| orders-lineitem, SF 10 | 16 | 174 | 172 | 164 | -6 % |
| 22 TPC-H queries, SF 10 | 16 | 1216 | 1148 | 1155 | -5.0 % |
| unique keys | 1 | 1556 | 1250 | 1096 | -30 % |
| part-lineitem, SF 10 | 1 | 2070 | 1714 | 1375 | -34 % |
| orders-lineitem, SF 10 | 1 | 1792 | 1274 | 1275 | -29 % |

Final version against DuckDB's join (`raw/final-*-1thread.csv`, medians of 5 runs; `raw/queries-values-sf1-*`, 54 runs), in ms:

| Query | SF 10, 1 thread | SF 1, 1 thread | SF 1, 16 threads |
|---|---|---|---|
| customer-orders | 500 / 314 (-37 %) | 7 / 20 (2.9 times) | 5 / 7 (1.4 times) |
| part-lineitem | 2172 / 1339 (-38 %) | 24 / 79 (3.3 times) | 9 / 13 (1.4 times) |
| orders-lineitem | 1759 / 1205 (-31 %) | 114 / 120 (+5 %) | 30 / 22 (-27 %) |
| filtered orders-lineitem | 1076 / 842 (-22 %) | 60 / 59 (-2 %) | 23 / 10 (-57 %) |
| 22 TPC-H queries | 10954 / 10691 (-2.4 %) | - | - |

At scale factor 1, DuckDB uses an array for the dense keys of customer and part, and the extension is slower there.

- Confirmed: unique keys (-23 %) and part-lineitem (-30 %) with 16 threads, both now faster than DuckDB's join; orders-lineitem -5 %.
- Refuted: the sum of the TPC-H queries does not change (+0.6 %, within the noise).
- One NULL among 8 million build rows, 16 threads: 193 ms against 189 ms before and 160 ms for DuckDB's join. The unchained join loses there.

## Checks

All 64 queries of `duckdb_extension/test` give the same results as DuckDB's join with 1 and 8 threads (128 of 128 comparisons) in the
release build, with AddressSanitizer, UndefinedBehaviorSanitizer and asserts, and with ThreadSanitizer (no report). As a control, a
ThreadSanitizer build without the lock in `Combine` gives 17 reports.

## Why queries 9 and 21 are slower than with DuckDB's join (EXPLAIN ANALYZE, 16 threads; no change made)

- Both versions of the queries read the same number of rows from every table, so the filters are not the reason.
- Query 21: the large joins compare two columns, so DuckDB computes them in both cases. The join with supplier takes 18 ms of CPU
  time instead of 3 ms, because DuckDB uses an array for this small key range. This explains only a small part of the 6 ms.
- Query 9: the join with orders builds a table of 15 million rows. Our build uses threads of its own, and the profile does not contain their time.
  Probably these threads compete with DuckDB's; this is not tested.
