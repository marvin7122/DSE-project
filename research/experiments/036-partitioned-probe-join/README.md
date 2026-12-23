# E036: order the probe side by hash partition before the join

Status: kept as a separate function, not used by `hash_join` (2026-12-23). Baseline: E055 (main). The expectations were
written before the measurement that tests them.

## Question

With 7'207'200 build tuples, the join takes 29 ns per probe, with 720'720 tuples 16 ns (E055, one match per probe). The
large table exceeds the L3 cache, so its probes probably wait for memory. Is it faster to partition the probe side first?

## Change

`partitioned_hash_join` copies the probe tuples into the order of their highest hash bits with a counting sort and then
calls `hash_join`. The table stays one global table: the same bits select the directory slot, so the probes of one
partition touch one contiguous part of the table. The output follows the partitions and not the probe order.
Source: Manegold et al., "Optimizing Main-Memory Join on Modern Hardware", TKDE 2002.

## Method

`partitioned_join_bench`, 4'194'304 probes, one match per key, hit fractions 0, 0.5 and 1, 16 to 4'096 partitions, 720'720
and 7'207'200 build tuples, three runs, medians. The backlog allows this experiment only if the plain join is limited by
the cache. The counters of the plain join decide this: at least 0.5 last-level misses per probe with hit fraction 1.

## Expectations

1. The condition holds for 7'207'200 tuples and does not hold for 720'720 tuples.
2. With 7'207'200 tuples and hit fraction 1, the best partition count makes the join at least 20 % faster, including the
   partitioning.
3. With 720'720 tuples, partitioning makes every join slower.
4. With hit fraction 0, partitioning makes the join slower for both sizes, because the filter rejects most probes after
   one access to the directory.
5. The partitioning itself takes 2 to 5 ns per probe.

## Second part: TPC-H keys (written after the first measurement, before the second one)

The first part used generated keys only. `tpch_replay_bench` now also measures `partitioned_hash_join` with 1'024
partitions, for all three tables. Expectations:

6. Over orders-lineitem, the largest table of the four joins, the unchained join gets at least 10 % faster. Rows with the
   same key stay next to each other, so the runs of E055 remain.
7. Over customer-orders and part-lineitem, whose tables are small, it changes by at most 10 %.
8. Over filtered orders-lineitem it gets slower, because about half of the probes find no match.

## Result, generated keys (server, `raw/`, medians of 3 runs)

Join time in nanoseconds per probe, including the partitioning:

| Build tuples | Hit fraction | Plain | 16 | 64 | 256 | 1'024 | 4'096 partitions |
|---|---|---|---|---|---|---|---|
| 720'720 | 0 | 1.87 | 5.17 | 6.33 | 4.45 | 4.54 | 6.58 |
| 720'720 | 0.5 | 9.55 | 10.10 | 11.20 | 8.85 | 8.77 | 10.84 |
| 720'720 | 1 | 16.20 | 13.33 | 14.16 | 11.94 | 11.75 | 13.73 |
| 7'207'200 | 0 | 9.17 | 9.37 | 11.44 | 8.61 | 8.86 | 9.58 |
| 7'207'200 | 0.5 | 20.22 | 17.10 | 18.60 | 15.88 | 15.66 | 17.42 |
| 7'207'200 | 1 | 29.52 | 23.53 | 24.13 | 21.43 | 20.68 | 21.98 |

1. Not decided: the counter reports 2.7 misses per probe for 720'720 tuples and 2.9 for 7'207'200. The small table fits
   into the L3 cache, so the counter `cache-misses` probably counts misses of the L2 cache on this processor.
2. Holds: 30 % faster with 1'024 partitions.
3. Refuted: with hit fraction 1, the small table gains 27 % and with 0.5 it gains 8 %. Only without matches it loses.
4. Holds for 720'720 tuples (at least 2.4 times slower). Refuted for 7'207'200: 6 % faster with 256 partitions.
5. Holds: 2.6 to 5.0 ns. 64 partitions take longer than 16 and 256; the reason is unknown.

## Result, TPC-H keys (server, `raw-tpch/`, 1'024 partitions, medians of 3 runs)

| Build side, probe side | Unchained | Chained | Robin Hood |
|---|---|---|---|
| customer, orders | 7.89 to 9.51 (+20 %) | 8.54 to 10.04 (+18 %) | 9.62 to 10.89 (+13 %) |
| part, lineitem | 9.48 to 12.08 (+27 %) | 11.17 to 11.88 (+6 %) | 7.37 to 9.23 (+25 %) |
| filtered orders, lineitem | 5.33 to 8.22 (+54 %) | 8.67 to 13.28 (+53 %) | 11.79 to 10.14 (-14 %) |
| orders, lineitem | 11.91 to 11.28 (-5 %) | 18.04 to 20.70 (+15 %) | 16.79 to 12.50 (-26 %) |

6. Refuted: 5 % faster instead of at least 10 %.
7. Refuted: 20 and 27 % slower.
8. Holds: 54 % slower.

Partitioning therefore pays off for large tables whose probe keys are in random order and mostly match. The TPC-H joins at
scale factor 1 have small tables or repeated keys, and there it costs more than it saves. `hash_join` does not use it, also
because it promises the order of the probe side.

## Third part: TPC-H at scale factor 10 (written before its measurement)

At scale factor 1, the largest build side has 1.5 million tuples. At scale factor 10 it has 15 million, far more than the
caches hold. Same benchmark, same keys otherwise. Expectations:

9. The unchained join over orders-lineitem gets at least 15 % faster with 1'024 partitions.
10. Over customer-orders (1.5 million customers) and part-lineitem (2 million parts), it gets at least 10 % faster, because the
    probe keys of these joins are in random order and always match.
11. Over filtered orders-lineitem it changes by at most 10 %.

## Result, TPC-H keys at scale factor 10 (server, `raw-tpch-sf10/`, 1'024 partitions, medians of 3 runs)

| Build side, probe side | Unchained | Chained | Robin Hood |
|---|---|---|---|
| customer, orders | 21.75 to 11.66 (-46 %) | 33.98 to 13.73 (-60 %) | 29.91 to 15.94 (-47 %) |
| part, lineitem | 23.23 to 10.31 (-56 %) | 40.34 to 14.11 (-65 %) | 21.99 to 10.81 (-51 %) |
| filtered orders, lineitem | 7.97 to 8.65 (+8 %) | 16.33 to 14.76 (-10 %) | 13.80 to 11.11 (-20 %) |
| orders, lineitem | 12.78 to 11.64 (-9 %) | 24.78 to 22.74 (-8 %) | 15.27 to 13.52 (-11 %) |

9. Refuted: 9 % faster instead of at least 15 %.
10. Holds: 46 and 56 % faster, much more than expected.
11. Holds: 8 % slower.

The size of the build side decides together with the order of the probe keys: the same two joins that lose 20 to 27 % at
scale factor 1 gain about half of their time at scale factor 10. E056 tests a join that makes this choice itself.

The DuckDB version of the server cannot export raw keys, so `raw-tpch-sf10/export_and_run.sh` exports text and converts it. The
same export at scale factor 1 reproduced the earlier trace files byte for byte.
