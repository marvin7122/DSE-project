# E062: DuckDB with and without the unchained join

Status: answered (2026-12-23). With one thread at scale factor 10, the 22 TPC-H queries take 2.5 % less time with the extension;
with 16 threads, there is no difference. The sections up to "Expectations" were written before any measurement. Step C3 of `planning/plan.md`.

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

E061 removes the second and the fourth cause.

## Final result (`raw/`, commit `e7f5016`, medians, milliseconds, DuckDB's join and unchained join)

| Query | SF 1, 1 thread | SF 1, 16 threads | SF 10, 1 thread | SF 10, 16 threads |
|---|---|---|---|---|
| customer-orders | 8, 22 | 4, 19 | 502, 426 (-15 %) | 52, 48 (-8 %) |
| part-lineitem | 25, 84 | 7, 26 | 2090, 1698 (-19 %) | 164, 170 (+4 %) |
| orders-lineitem | 115, 120 | 23, 24 | 1752, 1233 (-30 %) | 178, 167 (-6 %) |
| filtered orders-lineitem | 61, 58 | 19, 15 | 1118, 844 (-25 %) | 106, 100 (-6 %) |
| 22 TPC-H queries | 930, 920 (-0.9 %) | 240, 230 (-3.3 %) | 10980, 10710 (-2.5 %) | 1200, 1200 (-0.2 %) |

The runs have 5 to 11 repetitions. Six TPC-H queries contain no replaced join, so their difference shows the noise. Difference of the
total time per repetition, median and range:

| Setting | 16 queries with a replaced join | 6 queries without |
|---|---|---|
| SF 1, 1 thread | -1.2 % (-2.2 to +1.2) | 0.0 % (-3.1 to +1.6) |
| SF 1, 16 threads | -5.7 % (-9.0 to -1.2) | 0.0 % (-4.3 to +9.2) |
| SF 10, 1 thread | -3.1 % (-4.5 to -2.3) | -0.1 % (-0.2 to +1.0) |
| SF 10, 16 threads | -1.5 % (-6.8 to +2.2) | +0.4 % (-3.5 to +6.7) |

Only the result for scale factor 10 with one thread lies clearly outside the noise. The first runs of E061 gave -7 % and -3 % for 16
threads; this run with more repetitions replaces them.

Against the expectations:

1. Confirmed for the three joins (15, 19 and 30 % faster). The filtered join is faster too, not slower as expected, since E061 added
   the filters.
2. Confirmed: with 16 threads the differences are between -8 and +4 %.
3. Confirmed: the totals differ by at most 3.3 %.
4. Confirmed for the TPC-H queries, refuted for customer-orders and part-lineitem at scale factor 1, which take 3 to 5 times as long.
   There, DuckDB uses an array instead of a hash table.

The slowest queries with the extension at scale factor 10 are Q14 (+14 %) and Q9 (+9 %) with 16 threads and Q11 (+8 %) and Q21 (+7 %)
with one thread. Their causes are open.
