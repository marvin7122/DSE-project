# E041: separate the hot from the cold data of the tuple collector

Status: kept (2026-12-23). Baseline: E055 (main). The sections up to "Expectations" were written before the measurement.

## Observation

The collector keeps 56 bytes per partition in one record: the free places of the last chunk (16 bytes), the write mode, and
the chunk list (32 bytes). Every appended tuple reads and writes the first two; the chunk list changes once per 511 tuples.
With 1'024 partitions, the records take 56 KiB, more than the L1 data cache of 32 KiB.

## Change

Three arrays replace the records: free places, write modes, and chunk lists. An append then touches 17 bytes per partition,
17 KiB for 1'024 partitions. Source: Chilimbi et al., "Cache-Conscious Structure Definition", PLDI 1999.

## Expectations

1. `build_parallel1_large` and `build_parallel2_large` (1'024 partitions) get 1 to 5 % faster. More is unlikely, because the
   cache lines at the ends of 1'024 chunks take 64 KiB themselves.
2. `build_parallel8_large` changes by less than 3 %, because the memory bandwidth limits it (E012).
3. The builds with 720'720 tuples (at most 256 partitions) and all probes stay the same.

The rule of `research/PROTOCOL.md` decides: at least one KPI "better" and none "worse".

## Result (`ab.csv`)

| KPI | Before | After | Change | Verdict |
|---|---|---|---|---|
| build_parallel1_large | 9.41 | 8.78 | -6.7 % | better |
| build_fresh | 9.11 | 9.00 | -1.2 % | better |
| build_parallel8_large | 3.64 | 3.61 | -0.8 % | better |
| build_parallel2_large | 6.03 | 6.07 | +0.7 % | slower |

The other seven KPIs are "same".

1. Holds in part: one worker gains more than expected (6.7 instead of at most 5 %), two workers lose 0.7 %. The reason for
   the difference between one and two workers was not measured.
2. Holds: -0.8 %.
3. Holds except for `build_fresh`, which gets 1.2 % faster.

By the rule of the protocol the change is kept: three KPIs are better and none is worse. One is slower by less than 4 %.
