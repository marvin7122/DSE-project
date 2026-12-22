# E049: write the join output without a branch per match

Status: rejected (2026-12-22). Baseline: E048. The sections up to "Expectations" were written before the measurement.

## Observation

With 720'720 build tuples and one match per probe, the join takes 17.6 ns per probe, but counting the matches takes about
7.3 ns. E045 removed the mispredicted branches only from the count. The join still scans the slot with a plain loop and
branches on every key comparison.

## Change

The unchained table calls a visitor for every compared tuple and passes the comparison result as data. The first two
tuples of a slot are always compared, as in E045. The join writes every compared tuple to the next free place of a buffer
of 512 joined tuples and advances the place only for a match. A full buffer is appended to the output.

## Expectations

1. With one match per probe, the unchained join gets 20 to 40 % faster with 720'720 tuples, and less with 7'207'200.
2. With hit rate 0.5, it gets faster as well, but by less, because the filter branch stays.
3. With 8 matches per key, it changes by less than 5 %.
4. The chained and the Robin Hood join do not change, because their code does not change. All KPIs stay the same.

## Result (server, `join/`, medians of 5 alternating runs)

Unchained join, nanoseconds per probe, E048 to E049:

| Matches per key | Hit rate | 720'720 tuples | 7'207'200 tuples |
|---|---|---|---|
| 1 | 0 | 1.70 to 1.90 (+12 %) | 8.85 to 9.63 (+9 %) |
| 1 | 0.5 | 12.74 to 13.47 (+6 %) | 24.38 to 29.40 (+21 %) |
| 1 | 1 | 17.70 to 20.98 (+19 %) | 30.69 to 49.77 (+62 %) |
| 8 | 0 | 1.27 to 1.41 (+11 %) | 8.38 to 9.03 (+8 %) |
| 8 | 0.5 | 37.20 to 45.71 (+23 %) | 55.23 to 80.86 (+46 %) |
| 8 | 1 | 66.40 to 84.63 (+27 %) | 98.01 to 144.14 (+47 %) |

In every case, all 5 runs with the change are slower than all 5 runs without it.

Expectations 1, 2 and 3 are refuted. Expectation 4 holds: all KPIs are "same" (`kpis/ab.csv`), and the other tables change by
less than 4 %. The cause was not measured. A possible explanation: the place of the next output tuple depends on
a comparison whose tuple is still being loaded, so the output of all later probes waits for this load. A predicted branch
does not wait. `candidate.diff` holds the code, including the change of E048.
