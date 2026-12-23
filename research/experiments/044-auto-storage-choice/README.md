# E044: choose between linked and copied tuples automatically

Status: kept as a feature (2026-12-23). Baseline: E055 (main). The sections up to "Expectations" were written before the
first measurement.

## Question

The unchained table copies every build tuple a second time, the chained table links it. E015 found that the number of
probes decides which one is faster, not only the tuple size. Can a simple cost model choose the faster table?

## Change

`choose_storage` compares the cost of the second copy with the time that the expected probes save. The inputs are the
probes per build tuple, the hit fraction and the matches per hit; a query optimizer would estimate them, the benchmark
states the true values. The costs in `src/storage_choice.h` come from E015 and E030 and were fixed before this measurement.
`AutomaticStorageTable` holds the chosen table in a variant and is visited once per join, not once per probe.

## Method

`storage_choice_bench` measures build plus probes with one thread, for 720'720 tuples of 32 to 256 bytes, 1 and 16 tuples
per key, hit fractions 0, 0.5 and 1, and 0.25 to 16 probes per build tuple: 72 joins. Three runs, medians. The regret of a
rule is how much slower its choice is than the faster one of the two tables. Two simple rules serve as comparison: always copy,
and link only tuples of more than 64 bytes (the advice of the paper, Section 3.4).

## Expectations

1. The model chooses the faster table, or one that is at most 5 % slower, in at least 65 of the 72 joins.
2. Its mean regret is at most a third of the mean regret of each simple rule.
3. The variant costs nothing: the automatic time differs from the time of the chosen table by at most 3 % in at least 65 joins.
4. Wrong choices occur mostly without matches, because the saving per miss was measured only for tuples of 32 bytes.

Limitation: E037 and E045 made the unchained probe faster after E015, so the model probably links slightly too often.

## Correction of the benchmark (written after the first run, before the second one)

In the first run (`raw-alternating/`), the time of the automatic table differed by -25 to +36 % from the time of the same table
without the variant. The three variants alternated, so each build received the memory that another variant had released. A
probable cause is therefore the state of this memory, which was not measured. The second run repeats every variant in a row, as
a query engine with a stable workload would. The expectations and their limits stay as written above, and the second run
decides them.

## Result (server, `raw/`, medians of 3 runs, 72 joins)

| Rule | Mean regret | Largest regret | At most 5 % slower than the best |
|---|---|---|---|
| Cost model | 1.1 % | 17 % | 67 joins |
| Always copy | 33.5 % | 207 % | 41 joins |
| Always link | 38.4 % | 234 % | 35 joins |
| Link tuples of more than 64 bytes | 18.2 % | 168 % | 48 joins |

1. Holds: 67 of 72 joins.
2. Holds: the mean regret is 1.1 %, a third of the better simple rule would be 6.1 %.
3. Refuted: the automatic time is within 3 % of the chosen table in 61 joins, not in 65. The largest differences (8 to 18 %,
   about 1 ns per build tuple) occur for short joins without matches; there the automatic table is slower. Whether the variant
   or the state of the memory causes this was not measured.
4. Refuted: only one of the five wrong choices has no match (128 bytes, 16 probes per tuple, 14 %). The model links too
   often around one probe per tuple of 64 bytes (16 and 17 %) and for 4 probes per tuple of 128 bytes, half of them with
   match (16 %). E037 and E045, which made the unchained probe faster after E015, are a possible reason.

The costs were not adjusted to this result, because then no independent measurement would support them. The benchmark
gives the model the true number of probes and matches; with wrong estimates of a query optimizer, its choice gets worse.
Not measured: other table sizes and several threads.
