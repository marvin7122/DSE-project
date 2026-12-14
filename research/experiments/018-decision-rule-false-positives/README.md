# E018: how often the decision rule reports a difference that does not exist

Question: in E013 the rule called `probe_hit_m1_ns` 3.7 % better, although both `kpi_bench` binaries were
byte-identical. How often does that happen, and which rule avoids it?

Method: run one unchanged `kpi_bench` (commit 3188109) 200 times in a row, pinned to core 2 as in `run_ab.sh`. Every ten
consecutive runs form one A/B comparison of the binary with itself (A and B alternate), so there are 20 comparisons of
8 KPIs. Every verdict other than "same" is a false positive.

Decision, fixed before the measurement:

- at most 1 false positive in 160 verdicts: the rule stays, and E013 counts as bad luck;
- more: the threshold becomes, per KPI, the smallest whole percentage that yields no false positive in these 20
  comparisons, and at least 2 %. The verdicts of E002 to E009 are then checked against it and corrected where they change.

## Result

4 of 160 verdicts were false positives, in 3 of the 20 comparisons (`verdicts.csv`): `build_fresh` -2.1 % and
`build_reused` -2.6 % in the same comparison, `probe_half` +3.2 %, `probe_miss` -2.3 %. Together with E013, 4 of 21
comparisons of identical binaries would have kept or rejected a change that does not exist. The 2 % rule is too weak.

Deviation from the decision fixed above: that rule would give `probe_hit_m1` a threshold of 2 %, because it looks only
at these 20 comparisons, although E013 already showed a false 3.7 %. The threshold is therefore 4 % for every KPI. That is
at least as strict for every KPI as the planned thresholds (2 to 4 %), so no change is kept more easily.

Consequences:

- No verdict of E002 to E009 changes: the smallest one that was not "same" is 4.9 % (`probe_half`, E002), and every kept
  experiment improved at least one KPI by 7 % or more.
- An improvement below 4 % can no longer be shown with 5 + 5 runs. It would need more runs.
- 21 comparisons cannot show that 4 % is never exceeded by chance, only that it was not exceeded here.
