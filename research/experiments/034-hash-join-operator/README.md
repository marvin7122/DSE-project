# E034: hash-join operator over the three tables

Question: every benchmark so far probes with `count_matches`, which adds one to a counter per match and
materializes nothing. A real join operator must instead emit one output tuple per match. Does that
materialization change the ranking of the three tables (unchained, chained, Robin Hood), and what does it
cost per probe and per output tuple?

Change: a header-only join operator (`src/hash_join.h`) over the three tables, with separate functions
`hash_join` (inner), `semi_join` and `anti_join`. The probe that `lookup` and `count_matches` already share
privately (`for_each_match`) becomes public in all three table headers, filtered as before
(unchained/chained) and unchanged in behaviour, so that the operator appends one `JoinedTuple`
(build payload + probe payload, 16 bytes) per match inside the probe instead of allocating one
`std::vector<Payload>` per probe key through `lookup`. Probe input is a `ProbeTuple` (join key + payload).
A new benchmark (`bench/join_bench.cpp`) times the build separately from probe-plus-materialize over
multiplicity {1, 8} and hit fraction {0, 0.5, 1} at the paper's 720'720 build tuples and 4'194'304 probes,
and verifies the exact output tuple count before printing any time.

Hypothesis, written before the code and the measurement:

1. Materialization as 16-byte payload pairs preserves the count-only ranking of the three tables:
   the appended pair is two register-width stores into a sequential output array, so the probe's memory
   path (filter test, then the slot range / chain / probe sequence) still decides the time, and the
   unchained table's advantage at multiplicity 8 (sequential scan, Figure 3 of Birler et al.) carries over.
   The output write stream is common to all three tables, so it shifts all times by roughly the same
   per-output cost instead of reordering them.
2. A probe that the Bloom filter rejects (unchained/chained, hit fraction 0) does zero extra work
   compared with `count_matches`: the filter test returns before any output is touched, so join time per
   probe at hit fraction 0 matches the count-only probe within noise. Robin Hood has no filter and keeps
   paying its slot read, as in the count-only benchmarks (E013).
3. Semi- and anti-join need only existence of a match, not the matching payloads: at multiplicity 8 they
   should cost no more per probe than the inner join at multiplicity 1 apart from scanning cost, because
   they emit at most one 8-byte payload per probe tuple instead of one 16-byte pair per match. Limitation,
   stated up front in `src/hash_join.h`: `for_each_match` has no early exit, so existence is implemented
   as `count_matches(key) > 0` and still scans all duplicates of a matching key. The hypothesis is
   therefore about output cost only; a duplicate-scan saving would need an early-exit probe, which this
   experiment does not add.

Scope limits (deliberate, so that the measurement isolates materialization):

- One 64-bit join key (`JoinKey`) only; no composite keys, no string keys, no null semantics.
- Inner, semi and anti join only, as three separate functions; no outer joins and no join-kind parameter.
- Output order is unspecified: inner-join output follows probe order, but the order of the matches of one
  probe tuple is the table's scan order. Semi- and anti-join outputs do preserve probe order.
- Carried columns are unreachable by design: the tables' probe yields only the build `Payload`, never the
  `carried_columns` of `BuildTuple`, so the output can only pair payloads. With the payload read as a row
  number (as `generate_build_tuples` and the new `generate_probe_tuples` set it), this is a row-id join:
  the output names the matching rows on both sides, and a caller that needs further columns fetches them
  by row number afterwards. Widening the probe to yield whole build tuples is a separate experiment,
  because it changes how many bytes a match moves (16 bytes here against 32 bytes and up, see E015).
- Single-threaded probe; parallel probing and output partitioning are out of scope.
- This experiment adds the operator and its benchmark. The keep/revert decision of `PROTOCOL.md` applies
  to the public-probe change through the existing KPI gate (`make test`, then the server A/B run by the
  coordinating session); the join benchmark itself has no count-only baseline in this tree, so its first
  server run establishes the baseline numbers this README's hypothesis is checked against.

Method: correctness first (`tests/hash_join_test.cpp`, a sort-based reference join as oracle over all
three tables, including the semi/anti partition property), then `make test`, then a smoke run of
`join_bench` at reduced sizes locally. Server measurement, A/B decision, `LOG.md` entry and any commit
are owned by the coordinating session, not by this branch's implementation pass.

## Result (server, medians of 3 runs, `raw/`)

Code state: before E037. Nanoseconds per probe including the output, 4'194'304 probe tuples:

| Build tuples | Matches per key | Hit rate | Chained | Unchained | Robin Hood |
|---|---|---|---|---|---|
| 720'720 | 1 | 0 | 2.5 | 2.0 | 18.3 |
| 720'720 | 1 | 0.5 | 19.9 | 15.4 | 25.5 |
| 720'720 | 1 | 1 | 26.6 | 21.7 | 25.9 |
| 720'720 | 8 | 1 | 185.2 | 67.9 | 79.0 |
| 7'207'200 | 1 | 0 | 12.0 | 10.4 | 18.9 |
| 7'207'200 | 1 | 0.5 | 37.8 | 28.4 | 27.1 |
| 7'207'200 | 1 | 1 | 48.0 | 35.4 | 26.8 |
| 7'207'200 | 8 | 1 | 402.3 | 101.5 | 99.0 |

- Including the build, the unchained table has the highest throughput in 11 of the 12 cases. The exception is
  720'720 tuples with 8 matches per key and hit rate 0, where the chained table wins with its faster build
  (7.89 against 6.23 GB/s).
- Hypothesis 1 holds only for tables inside the L3 cache, and only in part: the unchained table stays the fastest, but
  Robin Hood moves ahead of the chained table when every probe has one match. With 7'207'200 tuples and matches, Robin
  Hood has the fastest probe. E045 and E039 follow from this result.
- Hypothesis 2 does not hold exactly: the join takes 2.0 ns per rejected probe, the count-only probe of E030 1.7 ns.
- Hypothesis 3 was not measured: `join_bench` runs inner joins only.
