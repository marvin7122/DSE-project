# E056: a join that chooses itself whether to partition the probe side

Status: kept as a separate function (2026-12-23). Baseline: E036. The sections up to "Expectations" were written before
any measurement. The limit of 2^19 slots below was raised to 2^20 after the first result.

## Observation

Ordering the probe side by hash partition changes the time of the unchained join by -56 to +54 % (E036). It pays off for
large tables whose probe keys are in random order and mostly match.

## Change

`unordered_hash_join` returns the pairs of `hash_join` in an unspecified order, so it may partition first. It does so if all of
these conditions hold:

- the directory has at least 2^19 slots,
- there are at least half as many probe tuples as slots,
- fewer than a quarter of 1'024 sampled probe tuples have the same key as their neighbor,
- at least a quarter of the sampled keys pass the filter.

The limits were chosen with the results of E036, so the joins of E036 cannot confirm them alone. The sizes 360'360, 1'441'440
and 2'882'880 and the hit fraction 0.25 are new.

## Method

`tpch_replay_bench` at scale factors 1 (three runs) and 10 (one run, because the three runs of E036 differed by less than
2 %), and `partitioned_join_bench` with 360'360 to 7'207'200 build tuples and hit fractions 0, 0.25, 0.5 and 1 (three runs).
The regret is the time of `unordered_hash_join` compared with the faster one of the plain and the partitioned join.

## Expectations

1. The regret is at most 5 % in 7 of the 8 TPC-H joins. The exception is orders-lineitem at scale factor 10, where the
   repeated keys prevent the partitioning that would save 9 %.
2. With the new sizes and hit fractions, the regret is at most 10 % in at least 80 % of the cases.
3. The sample costs less than 1 % of any join.

## First result (`raw-first-limit/`, medians)

TPC-H keys, nanoseconds per probe:

| Scale factor | Build side, probe side | Plain | Partitioned | Chosen | Regret |
|---|---|---|---|---|---|
| 1 | customer, orders | 7.86 | 9.47 | 7.97 | 1 % |
| 1 | part, lineitem | 9.47 | 12.01 | 9.48 | 0 % |
| 1 | filtered orders, lineitem | 5.36 | 8.28 | 5.38 | 0 % |
| 1 | orders, lineitem | 11.86 | 11.26 | 11.85 | 5.3 % |
| 10 | customer, orders | 21.72 | 11.67 | 11.66 | 0 % |
| 10 | part, lineitem | 23.16 | 10.29 | 10.29 | 0 % |
| 10 | filtered orders, lineitem | 7.94 | 8.63 | 7.96 | 0 % |
| 10 | orders, lineitem | 12.73 | 11.65 | 12.71 | 9 % |

1. Refuted: the regret is at most 5 % in 6 of the 8 joins, not in 7. The exceptions are the two joins over orders-lineitem.
2. Refuted: of the 14 cases with a new size or the new hit fraction, 9 (64 %) have a regret of at most 10 %. With 360'360
   tuples, the join partitions although this costs 24 to 44 %.
3. Not decided: the chosen join differs from the join that it selected by -0.7 to +1.4 %, which is no larger than the noise.

## Second limit (written before its measurement)

The least number of slots is now 2^20 instead of 2^19, so that the table with 360'360 tuples is not partitioned. All other
conditions stay. The sizes 540'540, 1'081'080 and 4'324'320 were not used for any decision. Expectation:

4. The regret is at most 10 % in at least 10 of these 12 cases.

## Second result (`raw/`, medians of 3 runs)

Nanoseconds per probe: plain join, partitioned join, `unordered_hash_join`, and the regret:

| Build tuples | Hit fraction 0 | 0.25 | 0.5 | 1 |
|---|---|---|---|---|
| 540'540 | 1.71, 4.31, 1.73 (1 %) | 5.95, 7.17, 7.16 (20 %) | 7.90, 8.17, 8.16 (3 %) | 12.67, 10.72, 10.70 (0 %) |
| 1'081'080 | 1.81, 4.67, 1.92 (6 %) | 8.23, 8.27, 8.28 (1 %) | 12.01, 8.98, 8.98 (0 %) | 20.03, 11.37, 11.34 (0 %) |
| 4'324'320 | 8.66, 8.22, 8.65 (5 %) | 14.80, 12.13, 12.07 (0 %) | 18.65, 13.88, 13.89 (0 %) | 26.57, 17.08, 17.05 (0 %) |

4. Holds: the regret is at most 10 % in 11 of 12 cases. The exception is the smallest table with hit fraction 0.25.

With 360'360 tuples, the join no longer partitions, and its regret is at most 1 %. The choices for the TPC-H joins at scale
factor 1 are the same as before, with a regret of at most 4.9 %. Scale factor 10 was not measured again, because its build
sides have at least 2^21 slots, so that the new limit changes no choice there.

Limitations: the limits fit the caches of this processor (1 MiB L2 cache per core, 32 MiB L3 cache). Only one thread and one
match per key were measured. The partitioned join needs memory for a copy of the probe side.
