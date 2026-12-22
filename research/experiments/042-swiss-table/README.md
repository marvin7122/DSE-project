# E042: Swiss table (control-byte groups, SIMD probe) as a third competitor

Written before the implementation, following `research/PROTOCOL.md`. Status: measured
(2026-12-22); the result is at the end, everything else was written before the measurement.

## Change

A build-once, probe-only join hash table in the Swiss-table layout (`src/swiss_hash_table.h`,
`src/swiss_hash_table.cpp`), interface-compatible with `RobinHoodHashTable` (construction from
`std::span<const BuildTuple>` with the calling thread alone, `lookup`, `count_matches`), plus its rows in
`bench/micro/micro_bench.cpp`. The unchained table does not change.

Layout, in one paragraph: the slots form groups of 16. A control-byte array holds, per slot, either the empty
marker `0x80` or a 7-bit hash fragment (H2) of the stored key; a separate slot array holds the `BuildTuple`s.
The highest hash bits (H1) select the home group; further groups follow in the triangular sequence
`+1, +2, +3, ...` (offsets `0, 1, 3, 6, 10, ...`), which visits every group exactly once because the group
count is a power of two. One SSE2 comparison of the 16 control bytes of a group against the broadcast H2 yields
every candidate slot of the group in one bit mask; only candidates are compared by full key. The table is sized
so that at most 7/8 of the slots are occupied (the growth threshold of Abseil), which leaves at least one empty
slot in the table.

Hash bit assignment (the convention of `src/key_hash.h` is kept: the highest bits select the home position, as
in all three existing tables): H1 is the highest `log2(group count)` bits, and H2 is bits 25 to 31, the highest
7 bits of the lower 32-bit half. H1 and H2 are disjoint as long as there are at most `2^32` groups, the same
bound that keeps the directory-slot bits and the Bloom tag bits (21 to 31, `src/bloom_tag.h`) disjoint in the
unchained and chained tables. Bits 25 to 31 sit inside the bit range this project already relies on for tags,
and each of them depends on many digest bits through the carries of the `hash64` multiplication, unlike the
lowest bits (bit `i` of a product depends only on input bits `0` to `i`). The known limitation of `hash64`
applies: the hash carries 32 bits of entropy, not 64 (`key_hash.h`), so a table whose H1 has more than about 25
bits cannot have an H2 that is fully independent of H1; the false-candidate rate then rises above `1/128` per
occupied slot, while correctness is unaffected because every candidate is checked by its full key. The test
suite distribution-tests bits 25 to 31 over dense keys the way `tests/key_hash_test.cpp` tests the highest
bits. Pre-implementation probe, 2^22 dense keys: counts per H2 value between 32'299 and 33'201 against a mean
of 32'768 (within 1.5 %), and, conditioned on one fixed value of the highest 10 bits (4012 keys), a chi-square
of about 138 at 127 degrees of freedom.

## Hypothesis

1. Probe without a match (`probe_miss_ns`, selectivity 0) is within a factor of 2 of the unchained table and at
   least 3 times faster than the Robin Hood table (20.0 ns in E013 against 2.3 ns for the unchained table, so
   at most about 5 ns). Mechanism: a miss reads only control bytes until the first group that contains an empty
   slot, usually the home group. The control array is one byte per slot, 32 times smaller than the slot array,
   and the probe never loads a 32-byte tuple or a 40-byte Robin Hood slot. It cannot quite match the unchained
   table, whose 16-bit Bloom filter (4 bits per key, false-positive rate about 1/168) rejects from an 8-byte
   directory entry: the H2 test has a per-slot false-candidate rate of about 1/128, so a group of 16 occupied
   slots produces a candidate tuple read in roughly one probe out of eight.
2. Probe with one match (`probe_hit_m1_ns`) is competitive with the unchained table: one random read of a
   control group, then the one tuple read, and the probe ends with the home group when that group still has an
   empty slot. The unchained table needs two dependent reads (directory entry, then tuple range).
3. Probe with eight matches per key (`probe_hit_m8_ns`) is worse than the unchained table, but not by the
   factor of the Robin Hood table. Reason: the eight duplicates of one key have the same hash, so they fill the
   slots of successive groups of the same triangular sequence, and the probe reads one whole group of control
   bytes per duplicate instead of scanning one contiguous, prefetchable range of tuples. There is no adjacency:
   the duplicates of a key are not next to each other in the slot array. For `d` duplicates the probe inspects
   O(d) groups (the heavy-hitter cost stated below). It is still ahead of Robin Hood, which walks one 40-byte
   slot at a time and pushes other keys away from their home slots.
4. The single-threaded build is slower per tuple than the counting-sort build of the unchained table (every
   insertion probes control groups at random positions and writes one tuple at a random slot), and faster than
   the Robin Hood build with duplicates (no shifting of stored tuples: each insertion writes its tuple once).
   The KPIs of the unchained table stay the same, because its code does not change.

## Duplicate semantics (the part that differs from a general-purpose Swiss table)

A join build side is a multiset: `lookup` must return every payload stored under a key and `count_matches`
must count all of them, so duplicates are first-class, independent entries. Abseil's tables and Folly's F14
hold at most one entry per key. Two rules of those designs would be bugs here, and the implementation avoids
both (both are also documented in the header):

- No stop at the first match. A unique-key `find` returns on the first H2 candidate whose full key compares
  equal. Here every candidate of every visited group is checked, because the remaining duplicates of the key
  may sit in this group or in later groups of the sequence.
- No stop at the first empty slot. A unique-key probe may stop at an empty slot within a group only in the
  sense of the group's empty test; it may never stop before the end of a group that contains an empty byte:
  insertion takes the first empty slot of the first group of the sequence that has one, so every duplicate of
  a key lies in a group that no earlier group of the same sequence "closes". Precisely: a probe continues to
  the next group while every group seen so far was completely full (no empty byte), checks all H2 candidates
  of each group, and stops after the first group that contains at least one empty byte. If a duplicate lay
  behind such a group, its insertion would have placed it in that group instead. Stopping earlier (at the
  first match, or at an empty slot while unexamined candidates of the same group remain) undercounts
  duplicates; stopping only at a fully empty group is unnecessarily slow but, unlike the other two, correct.

Build is single-threaded in this first version, as with the Robin Hood table (E013). A parallel build is a
separate experiment, if it ever pays.

Heavy hitters, stated honestly: for a key with `d` duplicates, insertion and probe both walk O(d) groups of
one triangular sequence (the groups also fill up with other keys whose sequences cross them, which only adds
groups). There is no representation of "one key, many payloads" — that is exactly the adjacency the unchained
table has and this table gives up. The test with 10'000 copies of one key exercises this path for correctness;
its cost is a measurement result, not a surprise.

## Sources

- Abseil, "Swiss Tables Design Notes" (2017, abseil.io/about/design/swisstables): control bytes with the
  empty/deleted markers in the sign bit and the 7-bit H2 in the remaining bits, groups of 16 probed with one
  SSE2 comparison, triangular (quadratic) probing over a power-of-two group count, "7/8ths full" growth
  threshold. Two adaptations for this project: H1/H2 bit roles are exchanged to keep the `hash64` convention
  (Abseil takes H1 from the low bits and H2 from the top 7 bits), and there is no "deleted" marker because the
  table is built once and never erased from.
- Folly F14 (`folly/container/detail/F14Table.h`, and the 2019 CppCon talk on F14): the same control-byte
  idea in 14-slot chunks that share a cache line with their metadata, and the argument that a miss should
  touch as few cache lines as possible. F14 stores the control bytes inside the chunk; this table keeps one
  separate control array (Abseil's layout), so a probe that finds no candidate reads no tuple bytes at all,
  at the price of a second, dependent cache line for the tuple on a hit.
- Project sources: interface and sizing conventions from `src/robin_hood_hash_table.h` (E013); hash bit
  budget from `src/key_hash.h` and `src/bloom_tag.h`; hot-path KPI definitions from `research/PROTOCOL.md`.

## Measurement plan (not part of this implementation pass)

`make micro` rows `build_swiss` and `probe_swiss/{miss,half,hit_m1,hit_m8}` next to the rows of the other three
tables (CodSpeed trends), and the server A/B protocol against the Robin Hood rows of the figure benchmarks for
a decision under `research/PROTOCOL.md`. Expectation 1 is the load-bearing one: if a miss is not within 2x of
the unchained table, the control-byte idea loses to the directory Bloom filter at this table size and the table
stays a documented negative result.

## Result (server, `make micro` with 9 repetitions, medians, `raw/micro.csv`)

Code state: before E037, 720'720 build tuples, one thread. Milliseconds per benchmark iteration:

| Benchmark | Chained | Unchained | Robin Hood | Swiss |
|---|---|---|---|---|
| build | 5.19 | 8.12 | 17.48 | 5.36 |
| probe, no match | 2.02 | 1.49 | 20.53 | 4.76 |
| probe, half of the keys match | 15.92 | 8.90 | 21.92 | 11.34 |
| probe, one match | 19.09 | 9.79 | 22.29 | 10.87 |
| probe, 8 matches | 41.01 | 11.58 | 51.30 | 33.15 |

1. Partly refuted: a probe without a match is 4.3 times faster than in the Robin Hood table, but 3.2 times slower than in
   the unchained table instead of at most twice as slow.
2. Confirmed: with one match, the Swiss table is 11 % slower than the unchained table.
3. Confirmed: with 8 matches it is 2.9 times slower than the unchained table and faster than Robin Hood.
4. Refuted: the Swiss build is 34 % faster than the unchained build, and about as fast as the chained build.

The control bytes do not replace the Bloom filter in the directory at this table size. The table stays as a third
competitor. Its fast build shows again that the build is the weak side of the unchained table for small inputs.
