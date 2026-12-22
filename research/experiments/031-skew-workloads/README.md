# E031: skew workloads

Question: every workload so far is uniform: each build key occurs the same number of times
(`generate_build_tuples`, one `multiplicity` for all keys) and each build key is probed with the same
probability (`generate_probe_keys`, uniform hit choice). Real join keys are skewed, and Birler et al. call the
unchained table "robust". This experiment adds skewed workloads and a benchmark that bounds that robustness
claim under three kinds of skew. It changes no table code; it is a harness experiment.

## Hypothesis

1. Probe popularity skew helps all tables and narrows the gaps between them. When most probes ask for a small
   set of popular keys, the directory entries and tuple ranges of the popular keys stay cache-resident, so the
   random-access cost that separates the chained table (one dependent load per match) from the unchained table
   (one contiguous scan) shrinks for every table.
2. Build-frequency skew hurts unchained probe misses that hash into heavy slots. A slot holding many distinct
   keys sets most of the 16 bits of its Bloom tag filter (each tuple sets 4 of 16 bits), so the filter of a
   heavy slot saturates towards all-ones and stops rejecting absent keys. A miss into such a slot then scans
   the whole slot range. The filtered probe should approach the unfiltered probe
   (`count_matches_without_filter`) as build skew grows, while probe misses on light slots keep the fast
   reject.
3. A single heavy hitter bounds the robustness claim. When one key holds 10 % of all build tuples, every hit
   on that key scans a range of 10 % of the table in the unchained and Robin Hood layouts and follows a chain
   of that length in the chained layout; no layout avoids the output cost of that many matches, but the cost
   per hit probe and the cost of misses sharing the heavy key's slot show how far "robust" reaches.

## Mechanism (why the effects above should appear)

- Cache residency: a Zipfian probe stream with exponent near 1 concentrates most probes on few keys. Those
  keys' directory lines, filter bits and tuple ranges are re-read constantly and stay in L1/L2, so the
  per-probe cost tends towards the in-cache cost for every table, independent of the table layout.
- Bloom-tag saturation: the unchained directory entry holds a 16-bit Bloom filter per slot
  (`unchained_hash_table.h`, `DirectoryEntry`). With 4 bits set per distinct key, a slot with `k` distinct
  keys has an expected `16 * (1 - (15/16)^(4k))` set bits (about 12.6 bits at `k = 8`, about 15.9 at `k = 32`).
  Build skew concentrates tuples into few keys, but the slot of a key is chosen by hash, so skew mainly makes
  the slot of each frequent key heavy in tuples; a miss hashing into a slot whose filter is saturated pays a
  full range scan that the filter exists to avoid.
- Heavy slot scan length: the unchained probe scans the contiguous range of one slot, and the chained probe
  follows one pointer per tuple of one chain. For a key with multiplicity `m`, a hit costs `O(m)` in both
  layouts, contiguous in the first and pointer-chasing in the second; Figure 3 of the paper measures the
  uniform version of this effect.

## Distributions

All generators are deterministic given their seed, return exact counts, and reuse `get_distinct_key` so that
rank `r` (1-based) names the scrambled key `get_distinct_key(r - 1)` and build and probe sides agree on which
key a rank denotes. Payload is the row number before shuffling, as in `generate_build_tuples`.

- Zipfian build side (`ZipfianBuildSideParameters`, `generate_zipfian_build_tuples`): rank `r = 1..D` has
  weight `r^-s / H_{D,s}` with `H_{D,s} = sum_{r=1..D} r^-s`. Tuple counts per rank are the deterministic
  largest-remainder apportionment of `tuple_count` over the weights, so the counts sum exactly to
  `tuple_count`, are non-increasing in rank, and give every distinct key at least one tuple (requires
  `distinct_key_count <= tuple_count`). Exponent 0 is the uniform workload. This is the standard Zipf law
  used for skewed join and cache workloads (Zipf, 1949; Gray et al., "Quickly generating billion-record
  synthetic databases", SIGMOD 1994).
- Zipfian probe side (`ZipfianProbeSideParameters`, `generate_zipfian_probe_keys`): exactly
  `round(hit_fraction * probe_count)` hits, as in `generate_probe_keys`; each hit draws a rank by inverse-CDF
  sampling over the precomputed Zipfian CDF. Generation is untimed, so the binary search per hit costs
  nothing in the benchmark. In aligned mode (`popularity_follows_build_frequency`) probe rank `r` is build
  rank `r`, so the most frequent build keys are also the most probed; in independent mode a seeded
  permutation of the ranks decouples probe popularity from build frequency. Misses use key indices at or
  behind `distinct_build_key_count`, as in `generate_probe_keys`.
- Heavy-hitter build side (`HeavyHitterBuildSideParameters`, `generate_heavy_hitter_build_tuples`): the key
  `get_distinct_key(0)` occurs exactly `heavy_key_tuple_count` times (an exact count, not a fraction, so that
  tests are exact); every remaining tuple carries a distinct key `get_distinct_key(1..)` once.

## Bench design

`bench/skew_bench.cpp`, following `probe_selectivity_bench.cpp` (CSV to standard output,
`BenchmarkOptions` for tuple/probe/repetition counts and seed, cross-table match-count equality exits
nonzero on mismatch):

- Zipfian sweep: build exponent in {0, 0.5, 0.99, 1.5} x probe exponent in {0, 0.99} x aligned
  {true, false} x hit fraction {0, 1}, with `D = 90'090` distinct keys at the default 720'720 tuples, so the
  uniform corner (both exponents 0) is the multiplicity-8 workload of Figure 3. The distinct count scales
  with `--tuples` to keep mean multiplicity 8. Combinations where probe popularity is meaningless (probe
  exponent 0, or hit fraction 0) are still emitted once with the irrelevant variable fixed, rather than
  repeated under two labels.
- Heavy-hitter rows: heavy-key share 1 %, 10 % and 50 % of the tuples, probed at hit fraction 0 (misses into
  arbitrary slots) and 1 (uniform hits over all distinct keys, so the heavy key is one probe target among
  many).
- Tables per row: chained, unchained, unchained without filter (`count_matches_without_filter`, the
  filtered-vs-unfiltered comparison that tests hypothesis 2), and Robin Hood. The build is rebuilt per build
  distribution and reused across probe distributions over the same build side.

Unit tests in `tests/workload_test.cpp` pin the generators down before any measurement: exact total and
distinct counts, non-increasing rank counts, uniform counts (plus or minus one) at exponent 0, the top key's
count equal to the largest-remainder apportionment of weight `1 / H_{D,s}`, exact probe hit counts, aligned
hits concentrated on rank 1 compared with the independent mode, identical output for identical seeds, and
the exact heavy-key count with all other keys unique.

## Result (server, 720'720 tuples: medians of 5 runs, 7'207'200 tuples: 3 runs)

Raw data: `../037-single-crc-hash/realistic/before/skew_bench_*`; code state before E037.

Limits added after the first run: that run was stopped after 86 minutes, because the Robin Hood build takes quadratic
time in the tuple count of the most frequent key (41'531 ns per tuple at build exponent 1.5, `partial_uncapped_720720.csv`).
The Robin Hood table is now skipped if a key has more than 10'000 tuples, and a sweep point uses fewer probes if they
would return more than 2^27 tuples.

Unchained / chained, nanoseconds per probe with 720'720 tuples:

| Build exponent | Probe exponent, order | No match | Every probe matches |
|---|---|---|---|
| 0 | 0 | 1.4 / 1.9 | 11.1 / 39.5 |
| 0 | 0.99, aligned | | 9.1 / 27.6 |
| 0.99 | 0 | 1.4 / 1.9 | 12.6 / 88.7 |
| 0.99 | 0.99, independent | | 9.0 / 41.9 |
| 1.5 | 0 | 1.4 / 1.8 | 7.8 / 59.8 |
| 1.5 | 0.99, aligned | | 10'123 / 86'170 |

1. Partly confirmed: popular probe keys make every table faster and the difference in nanoseconds smaller. The ratio does
   not shrink: with 7'207'200 tuples, the chained table is 3.2 times slower without and 3.7 times slower with popular keys.
2. Refuted: the time of a probe without a match does not depend on the build skew (1.4 ns and 8.3 ns). All tuples of one
   key set the same filter bits, so a frequent key does not fill the filter of its slot.
3. A key with 1, 10 or 50 % of the tuples does not slow the unchained probes down: 1.5 to 1.8 ns without a match, 6.8 to
   9.1 ns if every distinct key is probed equally often.

The unchained table is the fastest table in all measured cases with skew. This supports the robustness claim of the paper.
