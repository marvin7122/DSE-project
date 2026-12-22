# E051: choose the probe of the hash join by the observed matches

Status: kept (2026-12-22). The sections up to "Expectations" were written before the measurement. Baselines: E048 (single probes) and E050 (always blocks).

## Observation

Blocks make the join up to 30 % faster if at least half of the probes match, and up to 87 % slower if none matches (E050).
The hit rate is unknown before the join runs. If the time grows linearly with the hit rate, both probes take the same
time at a hit rate of about 0.2 with 720'720 build tuples.

## Change

The join splits the probe side into chunks of 1024 tuples. It probes a chunk in blocks if the chunk before it produced at
least 128 joined tuples (one per 8 probe tuples), and key by key otherwise. The first chunk is probed in blocks.
`join_bench` also measures the hit rates 0.05, 0.1 and 0.25.

## Expectations

1. Without matches, the join is at most 5 % slower than E048.
2. With hit rates 0.5 and 1, it is at most 3 % slower than E050.
3. With hit rates 0.05 to 0.25, it is at most 10 % slower than the better one of E048 and E050.

## First version: matches as the switch (`first-switch/`, 5 runs)

The switch counted joined tuples. With 8 matches per key and 7'207'200 tuples, hit rate 0.05 already produced 0.4 joined
tuples per probe, so the join used blocks although few probes matched: +15.6 % against E048, and +10.7 % with hit rate 0.1.
The final version counts the probe tuples whose key passes the filter, and uses blocks from 128 of 1024 on.

## Result (server, `final/`, medians of 3 alternating runs)

`e051w1` is the final code. Unchained join, nanoseconds per probe, E048 to E051:

| Matches per key | Hit rate | 720'720 tuples | 7'207'200 tuples |
|---|---|---|---|
| 1 | 0 | 1.71 to 1.75 (+2 %) | 8.85 to 9.37 (+6 %) |
| 1 | 0.05 | 4.07 to 4.05 (0 %) | 11.50 to 11.61 (+1 %) |
| 1 | 0.1 | 5.44 to 5.44 (0 %) | 13.31 to 13.42 (+1 %) |
| 1 | 0.25 | 8.64 to 6.84 (-21 %) | 17.91 to 15.92 (-11 %) |
| 1 | 0.5 | 12.78 to 9.37 (-27 %) | 24.70 to 20.08 (-19 %) |
| 1 | 1 | 18.47 to 16.08 (-13 %) | 31.55 to 29.40 (-7 %) |
| 8 | 0 | 1.27 to 1.30 (+2 %) | 8.37 to 8.59 (+3 %) |
| 8 | 0.05 | 5.10 to 5.21 (+2 %) | 12.55 to 12.64 (+1 %) |
| 8 | 0.1 | 8.14 to 8.60 (+6 %) | 16.24 to 16.52 (+2 %) |
| 8 | 0.25 | 18.36 to 16.45 (-10 %) | 27.63 to 28.36 (+3 %) |
| 8 | 0.5 | 37.40 to 29.75 (-20 %) | 55.38 to 47.30 (-15 %) |
| 8 | 1 | 66.40 to 53.90 (-19 %) | 97.50 to 87.17 (-11 %) |

1. Holds except for one case: +6 % instead of at most +5 % with 7'207'200 tuples and one match per key.
2. Refuted: with hit rates 0.5 and 1, the join is 2 to 17 % slower than E050 with its first benchmark (`e050old`).
3. Holds against E048 (at most +6 %). E050 was not measured with these hit rates in the same batch.

All KPIs are "same" (`kpis/ab.csv`).

## The compiler decides about 14 to 25 % of the join time

The code of E050 took 75 ns per probe with its first benchmark (8 matches, 7'207'200 tuples) and 93 ns after only the list
of hit rates in `join_bench.cpp` changed (`first-switch/`). `e050old` reproduces the 75 ns. The compiler inlines the join
differently. The variants `e051w2` (join not inlined) and `e051w3` (join and block probe not inlined) are within 6 % of
the final code in every case, so the final code does not depend on this decision, but it does not reach the 75 ns either.
