# E053: repeated probe keys in TPC-H joins

Status: answered (2026-12-22); it did not help the join (E054). Baseline: E035 (main). The sections up to "Expectations" were
written before the measurement.

## Observation

`lineitem` holds about four rows in a row per order. On the keys of orders-lineitem, the unchained table is only 1 % faster
than the chained table (E030), and E045 made this probe 7.9 % slower. The counters of E045 covered all three tables
together and did not explain it.

## Change (benchmark only)

`tpch_replay_bench` gets two more rows and four counter columns per row:

- `unchained_reuse`: if a key equals the key before it, return the count of the key before it without a probe.
- `unchained_batched`: `count_matches_batched` with blocks of 32 keys.

The same benchmark also runs with the table before E045 (`before-e045`).

## Expectations

1. `unchained_reuse` is at least 10 % faster for orders-lineitem and at most 5 % slower for the other three joins.
2. `unchained_batched` is faster for the two joins in which every probe matches and the keys are in random order
   (customer-orders, part-lineitem) by at most 10 %, because these tables fit into the L3 cache.
3. For orders-lineitem, E045 has fewer branch misses but more instructions per probe than the table before E045.

## Result (server, `raw/`, medians of 5 alternating runs)

Nanoseconds per probe on the unchained table; `before E045` is the single probe with the scan before E045:

| Build side, probe side | Single probe | Reuse | Blocks of 32 | Before E045 |
|---|---|---|---|---|
| customer, orders | 4.06 | 4.07 (0 %) | 4.04 (0 %) | 5.88 |
| part, lineitem | 4.77 | 4.85 (+2 %) | 4.43 (-7 %) | 6.93 |
| filtered orders, lineitem | 4.49 | 3.58 (-20 %) | 5.36 (+19 %) | 4.59 |
| orders, lineitem | 12.71 | 6.72 (-47 %) | 9.31 (-27 %) | 11.93 |

1. Holds, and the gain for orders-lineitem is much larger than expected.
2. Holds: 0 and -7 %.
3. Half refuted: E045 lowers the branch misses from 0.20 to 0.09 per probe, but it also needs slightly fewer instructions
   (35.3 against 36.1). It still takes 4.4 more cycles per probe with the same cache misses. The cause stays unknown.

A possible reason for the slow single probe: it runs 35 instructions per probe, so the 512 instructions that the processor
can reorder cover about 15 probes, but only 4 different orders. Reuse needs 17 instructions per probe, so that more
different orders, and more of their cache misses, overlap. This was not tested separately.
