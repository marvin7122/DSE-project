# E054: reuse the matches of repeated probe keys in the hash join

Status: rejected (2026-12-22). Baseline: E035 (main). The sections up to "Expectations" were written before the
measurement.

## Observation

Reusing the count of the key before makes the probe with the keys of orders-lineitem 47 % faster (E053). The join does not
do this yet.

## Change

The join looks at the first 64 tuples of every chunk of 1024 probe tuples. If at least 16 of them repeat the key before
them, it probes this chunk key by key and copies the joined tuples of the previous probe tuple for a repeated key. This
works for every table, so all tables use it. `tpch_replay_bench` also measures `hash_join` with every table.

## Expectations

1. The unchained join over orders-lineitem gets at least 25 % faster, and over filtered orders-lineitem at least 10 %.
2. The chained and the Robin Hood join over orders-lineitem get faster as well, by at least 15 %.
3. The other two TPC-H joins and all cases of `join_bench` change by at most 3 %.

## Result (server, `raw/`, medians of 3 alternating runs)

`hash_join` on the TPC-H keys, nanoseconds per probe, baseline to E054:

| Build side, probe side | Unchained | Chained | Robin Hood |
|---|---|---|---|
| customer, orders | 7.85 to 7.84 (0 %) | 8.68 to 8.59 (-1 %) | 10.60 to 9.58 (-10 %) |
| part, lineitem | 9.42 to 9.42 (0 %) | 11.20 to 11.25 (0 %) | 7.84 to 7.43 (-5 %) |
| filtered orders, lineitem | 7.26 to 8.30 (+14 %) | 8.55 to 8.48 (-1 %) | 11.78 to 10.46 (-11 %) |
| orders, lineitem | 12.56 to 18.11 (+44 %) | 17.71 to 18.00 (+2 %) | 16.95 to 15.75 (-7 %) |

1. Refuted: the unchained join gets slower exactly where the keys repeat.
2. Refuted: the chained join does not change, and the Robin Hood join gains 7 %.
3. Refuted for Robin Hood (-10 to +5 %) and for one case of the other tables with 720'720 tuples, 8 matches per key and hit
   rate 0 (+6 to +7 %, 0.1 ns). All other cases of `join_bench` change by at most 3.4 %.

The reuse replaces the probe in blocks, which already takes 12.56 ns for orders-lineitem, so its prefetching is lost. The
end of every run of equal keys is also a branch that is hard to predict; this was not measured. A version that removes
repeated keys inside the block probe would keep the prefetching. `candidate.diff` holds the code.

The benchmark rows for the join and the test with repeated probe keys stay.
