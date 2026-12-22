# E048: reserve the output buffer of the hash join

Status: kept (2026-12-22). Baseline: the merged state after E039 and E042. The sections up to "Expectations" were written
before the measurement.

## Observation

With 720'720 build tuples and one match per probe, `hash_join` took 21.7 ns per probe tuple (E034), but counting the
matches takes about 9 ns. The join appends every match to a `std::vector` that starts empty. The vector doubles its
capacity 22 times for 4'194'304 matches, copies all earlier matches each time, and touches new memory pages each time.

## Change

Reserve one output tuple per probe tuple before the first probe. Reserved pages that the join never writes cost address
space, but no page fault.

## Expectations

1. With one match per probe, the join gets at least 25 % faster with 720'720 build tuples, for all tables.
2. With 8 matches per probe, the gain is smaller, because the vector still has to grow three times.
3. Without matches, the time stays the same.
4. The profile of the baseline shows page faults and copies as the largest cost outside the probe.

## Result (server, `join_bench`, medians of 5 alternating runs)

`int2_*.csv` is the baseline, `e048_*.csv` the change. Nanoseconds per probe with one match per probe:

| Build tuples | Chained | Unchained | Robin Hood |
|---|---|---|---|
| 720'720 | 27.20 to 23.59 (-13.3 %) | 20.50 to 17.63 (-14.0 %) | 24.62 to 23.34 (-5.2 %) |
| 7'207'200 | 46.28 to 43.74 (-5.5 %) | 32.98 to 30.68 (-7.0 %) | 24.74 to 23.10 (-6.6 %) |

In every case with matches, all 5 runs with the change are faster than all 5 runs without it.

1. Refuted: the gain is 5 to 14 %, not at least 25 %.
2. Holds: with 8 matches per probe, the join gets 1.6 to 3.3 % faster.
3. Holds: without matches, the medians differ by at most 2.1 %.
4. Not confirmed: the kernel takes only 8.6 % of the samples (`symbols.txt`, all tables and cases together). The copies are
   inlined into the join, so the profile does not separate them from the probe.
