# E050: probe in blocks inside the hash join

Status: kept together with E051 (2026-12-22). Baseline: E048. The sections up to "Expectations" were written before the
measurement.

## Observation

The batched probe of E039 counts matches up to 33 % faster than single probes, but it is up to 81 % slower if no probe
matches. The hash join does not use it. E049 made the join slower, possibly because its output position waited for tuples
that were still being loaded.

## Change

The first two stages of `count_matches_batched` move into a function that also serves `for_each_match_batched`. The join
over the unchained table uses it: when a tuple is compared, its prefetch started up to 32 keys earlier. The scan itself
branches on every match, as in E048.

## Expectations

1. With 7'207'200 build tuples and hit rate 1, the unchained join gets 10 to 30 % faster.
2. With 720'720 build tuples and hit rate 1, it changes by less than 10 %, because the tuples are in the L3 cache.
3. Without matches, it gets 30 to 80 % slower. If 1 holds, the join has to choose the probe by the observed hit rate.
4. `count_matches_batched` keeps its speed (`batched_probe_bench`), and all KPIs stay the same.

## Result (server, `join/`, medians of 5 alternating runs)

Unchained join, nanoseconds per probe, E048 to E050:

| Matches per key | Hit rate | 720'720 tuples | 7'207'200 tuples |
|---|---|---|---|
| 1 | 0 | 1.70 to 2.77 (+63 %) | 8.84 to 9.04 (+2 %) |
| 1 | 0.5 | 12.98 to 9.07 (-30 %) | 24.28 to 19.52 (-20 %) |
| 1 | 1 | 17.64 to 15.59 (-12 %) | 30.71 to 28.14 (-8 %) |
| 8 | 0 | 1.26 to 2.37 (+87 %) | 8.36 to 8.58 (+3 %) |
| 8 | 0.5 | 37.19 to 27.57 (-26 %) | 55.31 to 42.52 (-23 %) |
| 8 | 1 | 66.40 to 49.65 (-25 %) | 98.02 to 75.06 (-23 %) |

In every case, all 5 runs of one version are on the same side of all 5 runs of the other version.

1. Holds for 8 matches per key (-23 %). With one match, the gain is 8 % and below the expected 10 %.
2. Refuted: the join over the small table gains more than the join over the large one.
3. Holds only for 720'720 tuples (+63 and +87 %). With 7'207'200 tuples, probes without a match cost 2 to 3 % more.
4. The KPIs are all "same" (`kpis/ab.csv`). `count_matches_batched` with blocks of 32 keys is 2 to 5.5 % slower
   (`batched_*.csv`, 3 runs). A likely reason is that the counts are now zeroed in a separate pass. Accepted, because one
   function now holds the probe stages for both uses.
