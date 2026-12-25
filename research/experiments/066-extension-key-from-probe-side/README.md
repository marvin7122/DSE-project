# E066: take the build key of the output from the probe side

Status: kept (2026-12-25). The hypothesis was written before the measurement.

## Observation

The preliminary measurement of E064 showed that leaving out the only build column saves the unchained join 1 to 3 %, but DuckDB's join up to
14 %. The reason is not a cheap row access: if the query needs no build column, DuckDB's optimizer leaves the list of output columns empty,
which means "all columns", and the build side still has the key. The extension stores the key in the row and reads it from there for
every match.

## Change

The join compares for equality and both keys have the same type, so the build key of a match equals its probe key. The output refers
to the probe key column, and the rows no longer contain the key. If no other build column is left, no row is read at all.

## Hypothesis

- Without a build column, the join over unique keys and part-lineitem at scale factor 10 take at least 10 % less time with 16 threads.
- With another build column and without the key in the output, nothing changes (less than 2 %).
- The sum of the 22 TPC-H queries at scale factor 10 with 16 threads falls by 1 to 4 %.

## Result (`raw/`, 16 threads, median in ms; 9 runs without a build column, 15 for TPC-H)

| Query | DuckDB's join | Before | Now | Now against before |
|---|---|---|---|---|
| unique keys, no build column | 148 | 185 | 142 | -23 % |
| part-lineitem, no build column | 148 | 166 | 117 | -30 % |
| orders-lineitem, no build column | 175 | 177 | 180 | +2 % |
| part-lineitem, with a build column | 162 | 165 | 165 | 0 % |
| 22 TPC-H queries | 1197 | 1156 | 1142 | -1.2 % |

- Confirmed for unique keys, part-lineitem and TPC-H (expected: at least 10 % and 1 to 4 %). TPC-H is at the lower end, and single
  queries of 10 to 50 ms vary by several percent between runs, so only the sum is meaningful.
- With a build column and without the key in the output, nothing changes for part-lineitem and orders-lineitem. Customer-orders went from
  41 to 43 ms, more than the expected 2 %; the timer has a resolution of 1 ms.
- E063 concluded from a query without a build column that the access to the row is not the main cause of the time with 16 threads. That
  conclusion was wrong: the query still read the key from the row.

The first version crashed, because DuckDB cannot store rows without columns; the comparison queries found that. The join now stores no
rows in this case. Checks: 88 comparisons with DuckDB's join return the same results in the release build, with the address and
undefined-behavior sanitizers, and with ThreadSanitizer, which reports nothing. For the control, a build without the lock in `Combine`, it reports 17 races.
