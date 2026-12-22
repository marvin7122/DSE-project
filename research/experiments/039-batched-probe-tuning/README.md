# E039: batched probe without a filter branch

Status: kept for probes with many matches (2026-12-22). Baseline: E045. The sections up to "Method" were written before
the server measurement; a laptop smoke run existed.

## Observation

With 7'207'200 tuples and one match per key, Robin Hood probes faster than the unchained table (E034: 26.8 against
35.4 ns), because an unchained probe that finds a match waits for two dependent cache misses, the directory entry and
the tuple. The existing batched probe prefetches both, but it tests the filter with a branch, which is mispredicted
often at a hit rate of 50 %, and it loads the directory entry three times.

## Change

`count_matches_batched` collects the keys that pass the filter in a list without a branch, prefetches the two tuples
that the scan of E045 reads, and writes the counts to memory that the caller provides.

## Expectations

1. 7'207'200 tuples: probes with matches get at least 30 % faster than key by key, with 32 or 64 keys per block.
2. 720'720 tuples (table inside the L3 cache): hit rate 50 % gets at least 10 % faster, because the filter branch is
   gone; hit rate 100 % changes by less than 10 %.
3. Hit rate 0: slower than key by key at 720'720 tuples, because every key pays for the candidate list.

If 1 holds and 3 holds, an operator should choose the variant by table size and expected hit rate.

## Method

`bench/batched_probe_bench`, 3 runs each with 720'720, 7'207'200 and 72'072'000 tuples.

## Result (server, medians of 3 runs, `first-version/`)

Nanoseconds per probe, key by key / blocks of 32 keys:

| Matches per key, hit rate | 720'720 tuples | 7'207'200 | 72'072'000 |
|---|---|---|---|
| 1, 0 | 1.47 / 2.66 (+81 %) | 6.52 / 9.07 (+39 %) | 7.92 / 12.36 (+56 %) |
| 1, 0.5 | 7.12 / 5.52 (-22 %) | 18.12 / 16.13 (-11 %) | 20.31 / 19.03 (-6 %) |
| 1, 1 | 7.35 / 7.01 (-5 %) | 26.17 / 22.54 (-14 %) | 29.54 / 24.30 (-18 %) |
| 8, 1 | 10.35 / 9.22 (-11 %) | 71.86 / 48.27 (-33 %) | 75.54 / 50.66 (-33 %) |

1. Holds only with 8 matches per key. With one match, blocks save 14 to 18 % instead of 30 %.
2. Holds. 3. Holds, and probes without a match are slower at every size.

The default block has 32 keys instead of 64: it is the best or second best size in all cases with matches and
7'207'200 tuples or more. An operator should use blocks only if it expects matches for many probes. No KPI changes
(`ab.csv`), because the KPIs probe key by key.

Rejected: prefetching up to 8 tuples per slot (`longer-prefetch/`) changes blocks of 32 keys by at most 2.4 %.
