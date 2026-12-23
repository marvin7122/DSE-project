# E059: why probes with 32-bit keys are faster

Status: answered (2026-12-23). Diagnosis of E043; no change of the table. The table is not faster with 32-bit keys: the list of
probe keys is half as large and evicts less of the table from the L3 cache. Every hypothesis was written before its measurement.

## Question

In E043, single probes with a match are 21 % faster with 32-bit keys than with 64-bit keys at 720'720 tuples (5.6 against 7.2 ns),
although the tuples have the same size and both hashes need one `crc32` and one multiplication. The reason was unknown.

## Method

`probe_counters.cpp` runs the probe loop of E043 for both key types and counts cycles, instructions, branch misses and L1 misses
per probe. It also computes the share of probes whose slot holds more than two tuples: `count_matches` scans two tuples without
a branch and needs a loop for more. Both orders of the two tables are measured, so that an effect of the memory placement shows.

## Possible reasons, each with the observation that it requires

1. The 32-bit hash spreads the keys better: the share of slots with more than two tuples and the branch misses are lower.
2. The compiler generates other code: the slots are equal, but the numbers of instructions or branch misses differ.
3. The memory placement differs: the times depend on the order of the tables, and all other counts are equal.

Expected: reason 2, because the gain is the same for dense and scattered keys.

## First result (`raw-counters/`)

None of the three reasons holds. The share of probes in slots with more than two tuples (15 %), the branch misses (0.20 per probe)
and the L1 misses (2.95 and 2.90) are equal or nearly equal; the order of the tables has no effect. The machine code of both loops
is the same except for the operand size and one additional `mov` in the 32-bit loop. Still, the 32-bit loop needs 5 to 8 fewer
cycles per probe.

## Fourth reason (written before its measurement)

The list of 7'207'200 probe keys has 58 MB with 64-bit keys and 29 MB with 32-bit keys. Every cache line of it passes through the
32 MiB L3 cache, which also holds the table (31 MB), and evicts lines of the table. `probe_key_width.cpp` stores the probe keys with 4 or
8 bytes for both tables and converts them in the loop. It also uses a short list of 720'720 keys. Expectation:

4. With the same width of the stored keys, the two tables differ by at most 5 %. With 7'207'200 probes, both tables are at least
   10 % slower with 8 bytes than with 4. With the short list, the width changes the time by at most 5 %.

## Second result (`raw-width/`, medians of 5 runs, nanoseconds per probe)

| Probe keys in the list | Table | Stored with 4 bytes | Stored with 8 bytes |
|---|---|---|---|
| 7'207'200 | 64-bit keys | 5.94 | 7.16 |
| 7'207'200 | 32-bit keys | 5.69 | 7.33 |
| 720'720 | 64-bit keys | 5.67 | 7.36 |
| 720'720 | 32-bit keys | 5.61 | 7.53 |

4. The width of the stored probe keys explains the difference: with the same width, the tables differ by at most 4 %, and 8 bytes cost
   21 to 34 % more than 4. The expectation for the short list is refuted: the width matters there as well. This leaves
   two mechanisms open.

## Two mechanisms (written before their measurement)

- Cache space: the table (31 MB) and the list together exceed the L3 cache (32 MiB), so the list evicts table lines. Then the
  width has no effect with a table of 180'180 tuples (8 MB), with either list.
- Cost per line of the list: reading twice as many lines costs the time itself. Then the width has the same effect in
  nanoseconds with 180'180 tuples.

With a list of 18'018 keys (72 or 144 KB, in the L2 cache), the width has no effect in both cases.
Expected: cache space.

## Third result (`raw-size/`, medians of 5 runs)

Table with 64-bit keys, nanoseconds per probe with stored keys of 4 and 8 bytes:

| Build tuples (table size) | List of 7'207'200 keys | 720'720 keys | 18'018 keys |
|---|---|---|---|
| 180'180 (8 MB) | 4.42, 4.66 (+0.24) | 4.39, 4.46 (+0.07) | 3.72, 3.70 (-0.02) |
| 360'360 (16 MB) | 4.59, 4.89 (+0.30) | 4.50, 4.58 (+0.07) | 3.84, 3.82 (-0.02) |
| 720'720 (31 MB) | 5.72, 7.12 (+1.39) | 5.55, 7.37 (+1.83) | 3.90, 3.88 (-0.03) |

The table with 32-bit keys behaves alike (+0.11 to +0.41 ns for the smaller tables, +1.65 and +1.98 ns for the large table with the
two longer lists).

The width matters much only if the table and the list together exceed the L3 cache, so the mechanism is the cache space. A small
cost per line of the list also exists: 0.2 to 0.4 ns for the longest list. The evictions themselves were not counted, because the
counter `cache-misses` of this processor does not count L3 misses.

## Consequences

- E043: a table with 32-bit keys is not faster by itself. Storing the probe keys with 4 bytes gives the same gain to the table with
  64-bit keys.
- The benchmarks with 720'720 tuples lie at the border of the L3 cache. Their results depend on the size of the other data that
  the loop reads, so the gain of 21 % does not carry over to other sizes.
