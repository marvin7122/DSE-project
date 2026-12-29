# E117: a per-query rule for TPC-H that the measurement can resolve, and E115's source judged by it

## Question

E115 was rejected because `tpch4` and `tpch6` with 16 threads were more than 3 % slower than the control, although the
timer resolved only 1 ms on queries of 13 to 28 ms and `new against control` added the control's noise to the
candidate. Part A: how is a query judged so that the limit can be resolved? Part B: does the source of E115
(`f6dace4`, unchanged) pass?

## Part A: the method

The method is in `research/PROTOCOL.md`, "Per-query gate". It was built and calibrated with `packed6` against copies of
it (the same bytes), before any candidate was measured with it:

1. Pilot: all 22 TPC-H queries (SF10), 24 rounds with 1 thread and 60 with 16, `packed6` against three copies of it.
2. Plan: per query the rounds that bring the interval's half width to half the limit, 1.5 times as many as the pilot's
   half width asks for, at least 20 and at most 100 (1 thread) or 300 (16 threads); 2 counted executions per start with
   1 thread, 10 with 16. A query whose time needs more than the cap and whose cycles need fewer is judged by cycles.
3. Proof run: one fresh evaluation with `packed6`, a copy of it (the A/A case) and a binary whose probe spins 8 times
   per probe row (`main` with `raw/slow-probe.patch`), next to each other in every round.
4. False alarms: 1000 whole evaluations drawn from the A/A rounds of the pilot and of the proof run.

### Results of part A

The first form of the rule (at least 12 rounds, no more rounds afterwards) failed: no query of the A/A case was found
over its limit, but 3 of 44 got no verdict because their interval was wider than planned (`raw/judge-aa.txt`), and
drawn evaluations objected somewhere in 96 % of the cases for this reason. The rule was therefore extended before any
candidate was measured: at least 20 rounds, and a query without a verdict gets more rounds until its interval is narrow
enough, at most 100 (1 thread) or 400 (16 threads). Whether rounds are added depends only on the width of the interval.

- False alarms: **0.2 %** of 1000 drawn evaluations object anywhere (`raw/prove-pool.txt`; with a cap of 300 rounds it
  was 5.6 %, almost all `tpch11` with 16 threads without a verdict). These are draws from measured rounds, not 1000
  measurements.
- Detection (`raw/judge-slow.txt`, one real evaluation, first form of the rule): the slowed probe is found over the limit
  in every query and thread count that it slows by 4 % or more: `tpch5` +5.5 % / +4.0 % and `tpch9` +6.6 % / +6.0 %
  (1 / 16 threads). No query below its limit was called over it.
- The margin with 16 threads is thin: in the A/A case single queries differed by up to 2.7 % between two copies of the
  same bytes (`tpch22`, limit 3 %), more than the bootstrap interval of one evaluation suggests; with 1 thread by up to
  1.7 % (`tpch16`, limit 2 %).
- Disturbance: 128 of 3'696 starts of the pilot and 130 of the proof run were discarded and repeated. A main source of
  such processor time was our own logins to the server, each of which runs the message-of-the-day scripts.
- Duration: 445 pairs of starts with 1 thread and 2'358 with 16, about 80 minutes for one candidate.

## Part B: E115's source, rules fixed before timing

The source is `f6dace4` unchanged. All data is measured afresh with the gate of part A; nothing measured in E115 enters
the verdict. Binaries: the three code layouts of the source that E115 built (`e115-final`, `e115-new2`, `e115-new3`)
against `packed6`, and for the shapes also the three layouts of `main` (`packed6`, `e115-old2`, `e115-old3`).
The ten shapes of `run_shapes.sh` are measured in rounds that start `packed6` and the other five binaries next to each
other: 12 rounds with 1 thread (2 counted executions per start) and 30 with 16 (10). TPC-H runs with the plan of part A (`raw/plan-gate.csv`)
and the rule for more rounds.

1. Shape `sparse_duplicates`, 1 thread: at least 4 % faster than `packed6` in the median of the three layouts; with
   16 threads not slower than the median of the layouts of `main`.
2. No other shape more than 1.5 % (1 thread) or 3 % (16 threads) slower than `packed6` in the median of the layouts.
   A shape's change is the 20 % trimmed mean of the paired ratios, per layout.
3. TPC-H total at most 1.005 of `packed6` with both thread counts: per layout the median over the complete rounds of
   the ratio of the summed query times, then the median of the layouts.
4. Every TPC-H query passes the gate of part A at both thread counts.
5. Correctness: the checks of E115 count if the source is byte-identical to `f6dace4`.

All hold: the change is kept. Otherwise it is rejected. No rule, plan or verdict changes after the timing.
