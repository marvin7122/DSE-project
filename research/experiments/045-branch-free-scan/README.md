# E045: compare the first two tuples of a slot without a branch

Status: kept (2026-12-22), with one known slowdown. Baseline: E037. The sections up to "Expectations" were written
before the server measurements.

## Observation

In E030 (with E037, 720'720 tuples), an unchained probe with exactly one match takes 0.70 branch misses, and a probe
without a match 0.01. The number of matches is constant, so the misses come from the length of the slot range: with
0.69 tuples per slot, a slot that holds the probed key holds 1 tuple in 50 % of the probes, 2 in 35 % and 3 or more in
15 %.

## Change

`count_matches` always compares the first two tuples and adds both results without a branch. Only slots with more than
two tuples enter a loop. One padding tuple behind the tuple array makes the second read legal.

## Expectations

1. Branch misses per probe with one match fall from 0.70 to about 0.2.
2. `probe_hit_m1_ns` falls by 10 to 20 %, because one branch miss costs about 15 of its 46 cycles.
3. `probe_half_ns` falls by less than 10 %, because the unpredictable filter branch stays.
4. `probe_miss_ns` and all builds stay the same. `probe_hit_m8_ns` stays the same or gets up to 2 % slower.

A variant that compares three tuples is measured as well. It mispredicts less often, but reads a second cache line more
often. The variant with the lower `probe_hit_m1_ns` is the candidate.

## Result (server, 9 rounds, `ab.csv`)

| KPI | Before | After | Change |
|---|---|---|---|
| probe_hit_m1 | 8.734 ns | 7.237 ns | -17.1 % |
| probe_half | 7.795 ns | 6.967 ns | -10.6 % |

The other nine KPIs are "same". Branch misses per probe with one match fell from 0.70 to 0.20.

Expectations 1, 2 and 4 hold. Expectation 3 does not: `probe_half` gained slightly more than 10 %.

A first version zeroed the padding tuple before the build, and `build_fresh` got 2.5 % slower. The final version zeroes it
after the build, and `build_fresh` is "same".

## Realistic workloads (`realistic/`)

TPC-H keys, medians of 5 alternating runs:

| Trace | Before | After | Change |
|---|---|---|---|
| customer_orders | 5.88 ns | 4.15 ns | -29.4 % |
| part_lineitem | 7.00 ns | 4.90 ns | -30.0 % |
| orders_selective_lineitem | 4.46 ns | 4.45 ns | -0.2 % |
| orders_lineitem | 11.82 ns | 12.76 ns | +7.9 % |

Weighted by the number of probes, the four joins together get about 6 % faster.

Skewed keys: 720'720 tuples are 0 to 19 % faster in all cases but three, which are at most 1.0 % slower. With 7'207'200
tuples, most cases are 2 to 13 % faster, but five cases with matches are 3 to 11 % slower.

**Known cost:** `orders_lineitem` is slower in all 25 pairs of runs. The cause is not known.
`orders-lineitem-counters.txt` excludes two explanations: the memory reads do not change, and the number of branch
misses falls, but the program needs 2.8 % more cycles for all three tables together.

## Rejected variants

- `three-tuples/`: compare three tuples without a branch. `probe_miss` +6.1 % (worse), `probe_hit_m1` only -4.4 %.
- `no-second-line/`: if the slot holds one tuple, compare this tuple twice instead of reading the next one. It tested the
  idea that the extra cache line causes the slowdown of `orders_lineitem`. The idea is refuted: that trace stays 9.3 %
  slower, and `probe_hit_m8` gets 5.8 % worse.
