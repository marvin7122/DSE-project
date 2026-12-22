# E037: Single-CRC hash for 64-bit keys

Status: kept (2026-12-22). The sections from "Verification" to "Local results" were written before the server run.

## Result (server, 9 rounds, `ab.csv`)

| KPI | Two digests | One digest | Change |
|---|---|---|---|
| probe_miss | 1.697 ns | 1.394 ns | -17.9 % |
| probe_half | 8.634 ns | 7.829 ns | -9.3 % |
| probe_hit_m1 | 9.352 ns | 8.668 ns | -7.3 % |
| build_fresh | 9.595 ns | 9.176 ns | -4.4 % |
| build_parallel1_large | 9.542 ns | 9.427 ns | -1.2 % |
| build_parallel8_large | 3.647 ns | 3.635 ns | -0.3 % |

The other five KPIs are "same"; none is slower or worse. Hypothesis 1 to 3 hold.

Hypothesis 4, the filter: at 720'720 tuples, 0.68 % of the absent keys pass instead of 0.65 %. The time saved per probe
is larger than this loss at every measured workload without matches.

## Realistic workloads (`realistic/`)

Both states were compared on the workloads of E031, E032 and E033, in alternating runs. Medians, unchained table:

- TPC-H keys (5 runs): customer-orders 6.39 to 5.89 ns, orders-lineitem 12.92 to 11.99 ns, selective orders-lineitem
  5.04 to 4.43 ns, part-lineitem 7.55 to 7.02 ns. Every run after the change beats every run before it.
- Skewed keys: probes without a match are 15 to 19 % faster in all cases.
- Slower cases: at 720'720 tuples, Zipf exponent 0.99 on both sides with independent popularity got 8.1 % slower. The
  slot of a popular probe key depends on the hash, so this case was repeated with three other seeds (`other-seeds/`):
  the new hash is 2.8, 5.1 and 12.3 % faster there. At 7'207'200 tuples, the Zipf 0.99 build of E032 is probed 2.6 to
  3.0 % slower after a single-threaded build; this was not repeated with other seeds.

## Consequence for the paper table

`PaperUnchainedHashTable` uses the same hash function, so it no longer computes the two digests of the paper's
`hash64`. The comment at its definition says so.

## Verification of the 32-bit-entropy claim about the old construction

The old `compute_key_hash(JoinKey)` in `src/key_hash.h` computed

```text
lower    = crc32_u64(kLowerSeed, key)          // zero-extended 32-bit digest
upper    = crc32_u64(kUpperSeed, key)          // zero-extended 32-bit digest
combined = lower | (upper << 32)
hash     = combined * 0x2545F4914F6CDD1D
```

A CRC is affine in its initial value (seed) over GF(2): changing only the
seed changes the digest by a term that depends on the seed difference and
the message length, not on the message bits. Both digests above hash the
same fixed-length (8-byte) message, so `lower ^ upper` is the same constant
for every key. The former test `upperDigestIsDeterminedByLowerDigest` in
`tests/key_hash_test.cpp` checked exactly this on 10'000 random keys
against the raw `_mm_crc32_u64` instruction. Therefore `upper` is a
function of `lower` (`upper = lower ^ C` for a fixed constant `C`),
`combined` ranges over at most `2^32` values, and multiplication by an odd
constant — a bijection on 64-bit words — cannot add entropy. The old hash
carries 32 bits of entropy, not 64. Two keys with the same lower digest
receive the same slot and the same tag, and no later step can separate
them. Removing one of the two CRCs therefore removes no information; it
only changes how the surviving 32-bit digest is spread over the 64-bit
hash word.

## Change

One idea only: compute one digest instead of two and widen it with the
multiplier construction already used for `NarrowJoinKey` (E014, the
`hash32` function of Birler et al. Figure 8, applied to a 64-bit key):

```text
d    = crc32_u64(kSeed, key)                   // 32-bit digest, zero-extended
hash = d * ((k << 32) + 1)                     // 64-bit product
```

Because `d < 2^32`, the product is `d + ((d * k) mod 2^32) * 2^32`:

- Low 32 bits of the hash are the digest `d` itself. Bits 21 to 31 of the
  hash — the 11 highest bits of `d` — index the Bloom tag table
  (`BloomTagTable::get_tag` in `src/bloom_tag.h`).
- High 32 bits of the hash are `d * k (mod 2^32)`. The highest bits of
  the hash select the directory slot (`get_slot_index`: `hash.bits >>
  slot_shift_`), so for directories of at most `2^32` slots the slot
  comes from the high bits of `d * k`.

Constants, chosen so that the only change is removing the second CRC:

- Seed: `0x243F'6A88`, the old `kLowerSeed` (first 32 fractional bits of
  pi), which is also the seed of the `NarrowJoinKey` overload. The old
  `kUpperSeed` disappears together with the second CRC.
- `k = 0x8648'DBDB`, the existing mixing constant of the
  `NarrowJoinKey` overload (the paper's constant for `hash32`). The full
  multiplier `(k << 32) + 1` replaces the old 64-bit mixing constant
  `0x2545'F491'4F6C'DD1D`; this replacement is forced by the
  construction, because only a multiplier with low half `1` puts the raw
  digest in the tag bits and `d * k` in the slot bits.

The `NarrowJoinKey` overload is not touched.

## Hypothesis, written before the code change

1. `probe_miss_ns` (locally about 1.7 ns per probe; server value to be
   measured) improves by 10–25 %: the miss path is hash, slot load, tag
   test, so removing one `crc32` (about 3 cycles of latency, one issue
   slot) plus the shift/or that combined two digests shortens the
   dependency chain that every probe pays before it can load its
   directory entry.
2. The build KPIs also improve, by a smaller share: the build hashes
   every tuple several times (partition index, count pass, scatter
   pass), so one CRC per hash is saved at each of those sites, but the
   build is dominated by memory traffic, not by hashing.
3. `probe_half_ns`, `probe_hit_m1_ns`, and `probe_hit_m8_ns` improve by
   less than `probe_miss_ns`, because hits additionally pay for tuple
   loads and the filter branch.
4. Filter quality is the risk, not a possible gain. Slot bits and tag
   bits now come from one digest through a single multiplication
   (`d` in the low half, `d * k` in the high half) instead of through a
   full 64-bit multiply of two (affinely dependent) digests. The two
   halves are correlated by construction. E014 measured the same
   construction for 32-bit keys: for dense keys 1.02 % of absent keys
   passed the filter against 0.64 % for the two-CRC hash (59 % more),
   while for random keys the difference was 4 % (0.66 % against
   0.64 %). A false-positive regression of that shape would cost time on
   every KPI with misses and can in principle eat the saved CRC. This is
   what the server A/B run has to decide; `bench/hash_bench` and
   `bench/filter_false_positive_bench` give a local early warning only.

KPI list in scope (all of `bench/kpi_bench.cpp`, see
`research/PROTOCOL.md`): `build_fresh_ns_per_tuple`,
`build_reused_ns_per_tuple`, `build_parallel8_ns_per_tuple`,
`build_parallel16_ns_per_tuple`,
`build_parallel1_large_ns_per_tuple`,
`build_parallel2_large_ns_per_tuple`,
`build_parallel8_large_ns_per_tuple`, `probe_miss_ns`,
`probe_half_ns`, `probe_hit_m1_ns`, `probe_hit_m8_ns`.

## Keep rule

Per `research/PROTOCOL.md`, this change is kept only if, on the server
A/B run (`research/run_ab.sh`, alternating binaries, pinned core,
`bench/ab_compare.cpp` decision rule), at least one KPI is "better" and
none is "worse"; a "slower" KPI does not forbid keeping it but must be
named here and in the log. Local (laptop) numbers are not a verdict.
A performance commit additionally needs the `Perf-Evidence:` trailer,
fingerprints, and raw runs described in the protocol, and may not change
or delete test lines: the `tests/key_hash_test.cpp` edits that this
candidate needs (see the commit plan in the return summary) must land as
a separate `harness:` commit at merge time.

## Paper-variant caveat (merge decision, not implemented here)

`PaperUnchainedHashTable` is
`BasicUnchainedHashTable<BuildTuple, PaperBuildPolicy, PaperCollectionPolicy>`,
and every table in the codebase — paper variant included — calls the
same free function `compute_key_hash(JoinKey)`. This candidate therefore
changes the hash of the paper comparison table as well, so a kept E037
would change what `bench/paper_comparison_bench` measures as "the
paper's" setup: the paper's Figure 8 specifies the two-CRC `hash64` for
64-bit keys. Whether the comparison table must keep the two-CRC hash
(a hash-policy split between the paper variant and the optimized table)
is a merge decision for a human. This candidate does not implement a
policy split.

## Source of the technique

Birler et al., "Simple, Efficient, and Robust Hash Tables for Join
Processing" (DaMoN 2024), Figure 8: the `hash32` construction
`crc * ((k << 32) + 1)`, here widened to a 64-bit input key by hashing
it with one `_mm_crc32_u64` instead of one `_mm_crc32_u32`. Local prior
measurement: `research/experiments/014-hash32/README.md`.

## Local results (laptop, non-verdict)

Measured 2026-12-21 on the laptop, candidate release build against the
pre-existing release binaries of the main checkout (baseline, read-only).
The laptop was under load (load average about 10) throughout, so all
times are inflated and noisy; false-positive shares are deterministic
and unaffected by load. None of this is a verdict.

Correctness gate: `make test` passes 73/73 tests (72 before, plus one
new distribution test; one existing test replaced, see the commit plan).
`clang-tidy -p build/debug --quiet tests/key_hash_test.cpp` exits 0.
The full release preset does not build in this worktree for a
pre-existing reason unrelated to this change (`-Werror=null-dereference`
in `bench/kpi_bench.cpp`, a file this candidate does not touch); the
three benchmark targets below were built individually from the release
preset and linked without errors.

`bench/hash_bench` (720'720 build keys, 4'194'304 absent keys;
`hash64` rows are `compute_key_hash(JoinKey)`; interleaved baseline/
candidate rounds, candidate `ns_per_hash` 1.31–1.41 against baseline
1.69–2.05 for dense keys, i.e. the candidate hash is roughly at parity
with `hash32` and clearly below the old two-CRC hash under the same
load, but no absolute number is trustworthy here):

| Keys   | Variant            | Absent keys that pass the filter |
|--------|--------------------|----------------------------------|
| Dense  | baseline `hash64`  | 0.6389 %                         |
| Dense  | candidate `hash64` | 0.6286 %                         |
| Dense  | `hash32` (E014)    | 1.0173 %                         |
| Random | baseline `hash64`  | 0.6352 %                         |
| Random | candidate `hash64` | 0.6582 %                         |

The dense-key filter regression that E014 measured for `hash32` does
not appear here (the candidate hashes the widened 64-bit key with
`crc32_u64`, not the 32-bit key with `crc32_u32`); the random-key share
rises by 3.6 % relative.

`bench/filter_false_positive_bench` (real `UnchainedHashTable`,
workload keys; model = analytic Figure-7 rate): the candidate is above
the baseline at every size, by 4–8 % relative. Two of the nine rows:

| Tuples | Model    | Baseline measured | Candidate measured |
|--------|----------|-------------------|--------------------|
| 360'360 | 0.6309 % | 0.6410 %         | 0.6711 %           |
| 720'720 | 0.6309 % | 0.6494 %         | 0.6768 %           |

`bench/filter_false_positive_model_bench` output is byte-identical for
baseline and candidate, as expected: it evaluates the analytic model
and never hashes a key.

Disassembly (`objdump -d --disassemble=<mangled symbol>` on the release
`bench/lookup_bench`, symbol
`BasicChainedHashTable<SizedBuildTuple<32>>::count_matches(JoinKey)`,
the closest out-of-line probe loop; the unchained table's
`count_matches` is fully inlined): the hash prologue before the slot
shift shrinks from 9 instructions (`mov` ×2 seeds, `crc32` ×2, `shl`,
`or`, `movabs`, `imul`, one pointer load) to 5 instructions (`mov`,
`movabs`, one pointer load, `crc32` ×1, `imul`). Across the whole
`lookup_bench` binary, `crc32` sites halve from 48 to 24.

