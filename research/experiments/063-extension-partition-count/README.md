# E063: why the extension is not faster with 16 threads

Status: answered, change kept (2026-12-23). The hypothesis was written before the sweep.

## Observation

At scale factor 10 with 16 threads, the table over part (2 million rows) takes 26 ms to build, but 17 ms with one thread. The table over
orders (15 million rows) takes 85 ms, against 238 ms with one thread, and another 7 ms to free the build tuples. DuckDB's whole build
phase, with a probe side of 1'000 rows, takes 26 ms (part) and 93 ms (orders) in total; the extension takes 43 and 120 ms. The scans take
only 5 % of the queries. Leaving out the build column does not help, so the extra access to the row is not the main cause.
(Corrected by E066: the query without the build column still read the key from the row.)

## Hypothesis

The fixed count of 1'024 partitions is too high for the 16-byte tuples of small tables: 16 workers with 1'024 partitions each write to
16'384 memory areas. With the best count, the table over part takes at most 10 ms with 16 threads, and the query over part and lineitem
is at least 8 % faster.

## Sweep (`sweep.txt`, time to build the table in ms, 16 workers, median of 9)

| Table | 1 worker | 1'024 partitions | Best count |
|---|---|---|---|
| customer, 150'000 rows | 2.0 | 14.7 | 1.4 (16) |
| orders, 1'500'000 rows | 18.8 | 9.6 | 5.3 (32) |
| part, 2'000'000 rows | 26.8 | 22.8 | 8.2 (64) |
| orders, 15'000'000 rows | 241.0 | 87.0 | 81.0 (256) |

Change: one partition per 65'536 tuples, at least 16 and at most 1'024. The workers also free the build tuples in parallel.

## Result (`raw/`, 16 threads, median of 15 runs, DuckDB's join also of 30)

| Query, ms | DuckDB's join | Before | Now | Now against DuckDB |
|---|---|---|---|---|
| customer-orders, SF 1 | 4 | 20 | 7 | +75 % |
| part-lineitem, SF 1 | 6 | 25 | 12 | +100 % |
| customer-orders, SF 10 | 50 | 48 | 40 | -19 % |
| part-lineitem, SF 10 | 164 | 171 | 165 | +1 % |
| orders-lineitem, SF 10 | 169 | 169 | 170 | +1 % |
| filtered orders-lineitem, SF 10 | 102 | 103 | 97 | -5 % |
| 22 TPC-H queries, SF 1 | 231 | 219 | 220 | -4.8 % |
| 22 TPC-H queries, SF 10 | 1186 | 1167 | 1130 | -4.7 % |

- Build: confirmed, the table over part takes 8.3 ms with the chosen count (expected: at most 10 ms).
- Query: refuted, part-lineitem is 4 % faster and not 8 %.

## What remains

- From 4 workers on, the build over 15 million rows hardly gets faster (77 to 81 ms), so it probably waits for the main memory.
- With 16 threads, the unchained join reads more cache lines from the main memory per row of lineitem than DuckDB's join: 1.52
  against 1.12 for part and 0.72 against 0.59 for orders (`ls_any_fills_from_sys.dram_io_all:u`, before this change). DuckDB's table
  points directly to the row with the key, whereas ours points to a tuple with the key, which points to the row. Not tested: storing
  the output columns in the tuple, as the paper does.
