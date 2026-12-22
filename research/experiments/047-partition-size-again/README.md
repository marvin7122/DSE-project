# E047: partition size of the single-threaded build, measured again

Status: rejected (2026-12-22), 128 KiB stay. Baseline: E045.

Observation: with 720'720 tuples, the build uses 256 partitions. The directory range of one partition takes 32 KiB, as
much as the whole L1 data cache. E016 chose the limit of 128 KiB per partition before the prefetching of E026 and the
hash of E037.

Change: at most 64 KiB, or at most 256 KiB, of tuples per partition instead of 128 KiB.

Expectations: 64 KiB makes construction faster and the collection slower, and the sum changes by less than 5 %. 256 KiB is
slower. If neither is better, the limit stays.

## Result (server, 9 rounds)

| KPI | At most 64 KiB | At most 256 KiB |
|---|---|---|
| build_fresh | +7.3 % (worse) | -1.8 % (better) |
| build_reused | +5.9 % (worse) | +5.5 % (worse) |

All other KPIs are "same". The sum for 64 KiB changes by more than the expected 5 %, and in the wrong direction.
