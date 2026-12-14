# E019: why `probe_hit_m1` differs between identical runs

Observation (200 runs of one binary, `../018-decision-rule-false-positives/kpis_identical.csv`): the values form groups
near 9.7, 9.95 and 10.3 ns. They correlate with `probe_half`, which probes the same table with other keys (0.67), but not
with `probe_hit_m8`, which probes another table (0.21), and not with the previous run (0.01).

Hypothesis: the place of the table in memory, which is fixed for one process, decides the time of its probes. It is either
the virtual address, which the kernel randomizes per process, or the physical pages.

Test: 100 runs without address randomization (`setarch --addr-no-randomize`), alternating with 100 ordinary runs. If
the virtual address is the cause, the standard deviation of `probe_hit_m1` drops to less than half. If it does not,
the virtual address is excluded.

Remedy, independent of the cause: more rounds per comparison. `resample.awk` draws 20'000 comparisons with N + N runs from
the 200 identical runs and counts how often the rule (4 %) reports a difference. Decision, fixed before the calculation:
the protocol uses the smallest N of 5, 7, 9, 11, 15 and 21 for which less than 0.1 % of the verdicts of every KPI are false.

Second test, added after the first results: two false positives in about twelve experiments (E013, E017) are more than
the resampling predicts for 5 + 5 runs (0.5 %). It draws both sides from runs of one file, but in an experiment A and B are
two files, and each file keeps its physical pages in the page cache between runs. Test: eight copies of one binary, 20
interleaved runs each. If the file matters, the means of the copies differ by more than the runs of one copy explain
(one-way analysis of variance, F above 2.1, the 5 % limit for 7 and 152 degrees of freedom).

## Result

False verdicts per KPI, in percent (`false_positives.csv`, the two KPIs with the highest rates):

| Runs per side    | 5     | 7     | 9     | 11 |
|------------------|-------|-------|-------|----|
| `probe_hit_m1`   | 0.495 | 0.155 | 0.010 | 0  |
| `build_parallel16` | 0.085 | 0.005 | 0.005 | 0 |

- The virtual address is excluded: the standard deviation of `probe_hit_m1` is 1.35 % with address randomization and 1.37 %
  without (`address_randomization.csv`).
- The binary file is excluded: the means of eight copies differ by no more than the runs of one copy explain (F = 0.83,
  `file_copies_variance.csv`). The copies differ measurably only for the two single-threaded builds (F = 3.2 and 2.2),
  by at most 1.4 %, which is far below the 4 % threshold.
- That leaves something that a process draws at its start and keeps. The physical pages of the table are the most likely
  candidate. This was not tested.

Decision by the rule above: 9 runs per side are the smallest number below 0.1 % for every KPI, so `run_ab.sh` now runs 9
rounds. The comparison with "two false positives in twelve experiments" was flawed: the one of E013 occurred under the
old threshold of 2 %, where experiment 018 had found 2.5 % false verdicts.
