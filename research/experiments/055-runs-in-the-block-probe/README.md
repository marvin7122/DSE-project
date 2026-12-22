# E055: probe once per run of equal keys inside the block probe

Status: kept (2026-12-22). Baseline: E035 (main), with the benchmarks of E054. The sections up to "Expectations" were
written before the measurement.

## Observation

Reusing the matches of repeated keys lost the prefetching of the block probe and made the join over orders-lineitem 44 %
slower (E054).

## Change

If at least 16 of the first 64 tuples of a chunk repeat the key before them, the unchained table first collects the start of
every run of equal keys, without a branch, and sends only these keys through the stages of the block probe. The last stage
compares the tuples of the slot once per probe tuple of the run. The chained and the Robin Hood table do not change.

## Expectations

1. The unchained join gets at least 15 % faster over orders-lineitem and at least 10 % over filtered orders-lineitem.
2. The other two TPC-H joins and all unchained cases of `join_bench` change by at most 3 %.

## Result (server, `raw/`, medians of 3 alternating runs)

`hash_join` on the TPC-H keys, nanoseconds per probe, baseline to E055:

| Build side, probe side | Unchained | Chained | Robin Hood |
|---|---|---|---|
| customer, orders | 7.83 to 7.86 (0 %) | 8.71 to 7.99 (-8 %) | 10.61 to 9.53 (-10 %) |
| part, lineitem | 9.48 to 9.45 (0 %) | 11.13 to 10.54 (-5 %) | 7.84 to 7.43 (-5 %) |
| filtered orders, lineitem | 7.32 to 5.33 (-27 %) | 8.29 to 8.62 (+4 %) | 11.78 to 11.76 (0 %) |
| orders, lineitem | 12.45 to 11.88 (-5 %) | 17.72 to 17.79 (0 %) | 17.02 to 16.80 (-1 %) |

The code of the chained and the Robin Hood join did not change, but their times change by up to 10 %. Changes of this size
can therefore come from the layout of the program. Only the -27 % are clearly larger.

1. Holds for filtered orders-lineitem. Refuted for orders-lineitem: -5 % instead of at least -15 %.
2. Holds for the TPC-H joins. In `join_bench`, two of 24 cases exceed 3 %, both with 720'720 tuples and hit rate 0:
   +3.7 % and +6.2 %, which is less than 0.1 ns per probe.

All KPIs are "same" (`kpis/ab.csv`).
