# E062: DuckDB with and without the unchained join

Status: answered for the first version of the extension (2026-12-23): DuckDB is faster with its own join. The sections up to
"Expectations" were written before any measurement. Step C3 of `planning/plan.md`.

## Question

How much of the speedup of the hash table remains in whole SQL queries, and is DuckDB faster with the extension?

## Method

`run_queries.sh` runs every query with the unchained join on and off in one DuckDB process, five times each in turn after one
unmeasured run, with 1 and 16 threads, on TPC-H at scale factors 1 and 10. The tables are in DuckDB's buffer cache. The queries are the
four joins of E033, reduced to a scan, a join and two sums, and all 22 TPC-H queries. The value is the median of DuckDB's own timer.

Two differences are not the hash table: DuckDB's join filters the probe scan by the key range and a Bloom filter of the build side, and
it uses an array instead of a hash table if the keys are dense ("perfect hash join"). Both stay on, because a user has them as well.

## Expectations

1. The four joins at scale factor 10 with one thread: customer-orders, part-lineitem and orders-lineitem are at least 10 % faster
   with the unchained join. The filtered orders-lineitem is slower, because DuckDB's filters remove its non-matching rows in the scan.
2. The same four joins with 16 threads: the differences are smaller than with one thread.
3. All 22 TPC-H queries together (sum of the medians) differ by at most 10 % at both scale factors, because scans and aggregations
   take most of the time.
4. No query is more than twice as slow with the unchained join.

## Result of the first version (`raw-first/`, medians, milliseconds, DuckDB's join and unchained join)

| Query | SF 1, 1 thread | SF 1, 16 threads | SF 10, 1 thread | SF 10, 16 threads |
|---|---|---|---|---|
| customer-orders | 8, 25 | 4, 24 | 508, 526 (+4 %) | 51, 63 (+24 %) |
| part-lineitem | 25, 89 | 6, 30 | 2078, 1898 (-9 %) | 168, 201 (+20 %) |
| orders-lineitem | 115, 157 | 22, 32 | 1740, 1689 (-3 %) | 176, 308 (+75 %) |
| filtered orders-lineitem | 60, 93 | 19, 19 | 1130, 1143 (+1 %) | 105, 171 (+63 %) |
| 22 TPC-H queries | 920, 1040 (+13 %) | 240, 260 (+11 %) | 10940, 12270 (+12 %) | 1200, 1440 (+20 %) |

1. Refuted: only part-lineitem comes close to 10 % (9 %).
2. Refuted: with 16 threads, the unchained join is 20 to 75 % slower.
3. Refuted: all TPC-H queries together are 11 to 20 % slower.
4. Refuted: customer-orders and part-lineitem at scale factor 1 take 3 to 6 times as long.

## Where the time goes

- If the build keys span at most 1'048'576 values, DuckDB uses an array instead of a hash table (`CanDoPerfectHashJoin`). This holds
  for customer and part at scale factor 1 and for the small tables of the TPC-H queries.
- DuckDB removes probe rows in the scan by the key range and a Bloom filter of the build side. The unchained join does not. Without
  this filter, DuckDB's time for the unfiltered joins orders-lineitem and part-lineitem stays the same (1.66 and 2.06 s).
- In a profile of part-lineitem with one thread, the unchained join spends 60 % in the probe and 14 % on reading the output columns
  from DuckDB's rows. This read is a second cache miss per match, which the replay of E033 does not have.
- With several threads, the build copies all build tuples into one array before it partitions them.
