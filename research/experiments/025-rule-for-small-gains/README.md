# E025: a decision rule that accepts small gains

Reason: the project accepts every improvement, no matter how small (decision of the project owner, 2026-12-14). The rule of
E018 required 4 %, so it could not accept a smaller gain, even if it was certain.

New rule: B is better if it wins at least 74 of the 81 pairs of an A run and a B run and has the lower median. Only the
reliability of the difference counts, not its size. If both programs were equally fast, 45 of the 48'620 possible orders of
the 18 runs would pass (0.093 %).

The rule was fixed while the result of E023, the experiment that was running, had not been read. E023 is measured again.

## Calibration on identical programs

`calibrate.awk` simulates 20'000 comparisons per KPI with 9 + 9 runs (`false_positives.csv`), without a minimum gain:

| Source of the runs | False "better" per KPI | Sum over the 8 KPIs |
|--------------------|------------------------|---------------------|
| 200 runs of one binary (E018)              | 0.03 to 0.13 % | 0.7 % |
| Two different copies of one binary (E019)  | 0.06 to 0.33 % | 1.1 % |

So about 1 of 100 experiments without any effect would be kept by mistake, up to now fewer than 1 of 1'000. That is the
price for accepting small gains. `build_parallel8_large` did not exist when these runs were made.

## What the rule does not see

A gain below about 1 % may come from a different position of the code in memory instead of the idea of the experiment:
in E015, `probe_hit_m8` is 0.7 % "better", although the probe of 32-byte tuples was not changed on purpose.

## Effect on earlier experiments

- All kept performance experiments with 9 rounds (E021, E022) stay kept. E022 now names `build_parallel8` "slower".
- E008 (prefetching) would show `build_parallel16` 1.0 % better, but with 5 rounds, where the rule is much weaker (4 of 252
  orders, 1.6 %). It is measured again as E026.
- E017 stays rejected, because four KPIs are worse.
