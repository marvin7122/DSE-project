# E043: the unchained table with 32-bit keys

Status: kept as a feature (2026-12-23). Baseline: E055 (main). The sections up to "Expectations" were written before the
measurement.

## Question

Many join columns are 32-bit integers. The paper has a hash function for them (`hash32`), which no table of this project
uses. E014 found that 59 % more absent keys pass the filter with `hash32` if the keys are dense. Since E037, the 64-bit hash
also needs only one `crc32` instruction. Does a table for 32-bit keys gain anything?

## Change

`BasicUnchainedHashTable` takes its key type from the build tuple. `NarrowUnchainedHashTable` uses `NarrowJoinKey` in tuples
that still have 32 bytes, so that only the hash and the comparison differ. The join operators and the other tables keep
64-bit keys.

## Method

`narrow_key_bench` with the same key values in both tables, dense (0, 1, 2, ...) and scattered, 720'720 and 7'207'200
tuples, one tuple per key, three runs, medians. The KPIs check that the table with 64-bit keys does not change.

## Expectations

1. All times of the two tables differ by at most 3 %, because both hashes need one `crc32` and one multiplication.
2. For dense keys, more absent keys pass the filter with 32-bit keys than with 64-bit keys, by at most 20 %: the gap of
   E014 came from the second digest, which E037 removed.
3. All KPIs are "same".

## Result (server, `raw/`, medians of 3 runs)

Nanoseconds per build tuple or per probe, 64-bit keys to 32-bit keys:

| Measurement | 720'720, dense | 720'720, scattered | 7'207'200, dense | 7'207'200, scattered |
|---|---|---|---|---|
| Build | 7.30 to 7.57 (+4 %) | 7.48 to 7.60 (+2 %) | 10.39 to 10.53 (+1 %) | 10.47 to 10.55 (+1 %) |
| Probe with match | 7.15 to 5.62 (-21 %) | 7.20 to 5.65 (-22 %) | 26.17 to 25.56 (-2 %) | 26.07 to 25.34 (-3 %) |
| Probe without match | 1.03 to 1.05 (+2 %) | 1.03 to 0.96 (-7 %) | 5.82 to 5.86 (+1 %) | 5.80 to 5.86 (+1 %) |
| Blocks, with match | 7.42 to 7.05 (-5 %) | 7.41 to 7.02 (-5 %) | 19.95 to 20.43 (+2 %) | 19.90 to 20.54 (+3 %) |
| Blocks, without match | 2.64 to 2.82 (+7 %) | 2.64 to 2.50 (-5 %) | 8.57 to 8.06 (-6 %) | 8.57 to 8.07 (-6 %) |
| Absent keys that pass the filter | 0.66 to 1.30 % | 0.66 to 0.65 % | 0.96 to 0.96 % | 0.94 to 0.95 % |

1. Refuted: single probes with a match are 21 % faster with 720'720 tuples, and several other cases differ by 4 to 7 %.
   E059 found the reason: the list of 32-bit probe keys is half as large and evicts less of the table from the L3 cache. The
   table itself is not faster.
2. Refuted: with 720'720 dense keys, twice as many absent keys pass the filter; with 7'207'200 dense keys, the share is
   the same. The weakness of `hash32` for dense keys therefore remains and depends on the number of keys.
3. Holds: all KPIs are "same" (`kpis/ab.csv`), so the table with 64-bit keys is unchanged.

The table keeps the key type as a parameter. The joins and the other tables still use 64-bit keys only.
