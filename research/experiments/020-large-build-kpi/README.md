# E020: a KPI for a build that exceeds the L3 cache

Change: `kpi_bench` also measures `build_parallel8_large_ns_per_tuple`: 7'207'200 tuples, 1'024 partitions, 8 threads. In
E017 a change made this build 14 % faster and the small ones slower, and no KPI could show the gain.

Method: 100 runs of the unchanged code with the new `kpi_bench`, resampled as in experiment 019. The KPI is usable if
the decision rule with 9 runs per side gives less than 0.1 % false verdicts.

## Result

The new KPI is the most stable one: 4.20 to 4.24 ns per tuple in 100 runs, and no false verdict in 20'000 simulated
comparisons, also with 5 runs per side (`false_positives.csv`). The other KPIs stay below the limit of 0.1 %, with
`probe_hit_m1` the highest at 0.03 %. The KPI is used from E021 on.
