# E014: `hash32` for 32-bit keys

Change: the second hash function of Figure 8 in Birler et al., as an overload of `compute_key_hash` for the new type
`NarrowJoinKey` (32 bits). It needs one `crc32` instruction and one multiplication, `hash64` needs two, a shift, an `or`
and the multiplication.

The tables keep 64-bit keys, because the microbenchmarks of the paper use 32-byte tuples and this project has one tuple
type. The function is therefore measured on its own (`bench/hash_bench.cpp`).

Expectations, written before the measurement:

1. Cost: the `crc32` instructions dominate (Zen 4 starts one per cycle), so `hash32` takes about half the time per key.
2. Quality: for dense and for random keys, the share of absent keys that pass the Bloom filter of their slot differs by
   less than a tenth between both functions (720'720 keys, 2^20 slots).
3. The KPIs stay the same, because no table uses the new overload.

## Result

Three runs, which agree to 0.5 % (`hash_run*.csv`; 720'720 build keys, 4'194'304 absent keys):

| Keys   | Function | ns per hash | Absent keys that pass the filter |
|--------|----------|-------------|----------------------------------|
| Dense  | `hash32` | 0.37        | 1.02 %                           |
| Dense  | `hash64` | 0.55        | 0.64 %                           |
| Random | `hash32` | 0.37        | 0.66 %                           |
| Random | `hash64` | 0.55        | 0.64 %                           |

1. Refuted: `hash32` takes 34 % less time, not half. The assumption that only the `crc32` instructions count was too
   simple.
2. Refuted for dense keys: 59 % more absent keys pass the filter than with `hash64`. For random keys the difference is
   4 %, as expected.
3. Confirmed: both `kpi_bench` binaries are byte-identical, all KPIs are the same (`ab.csv`).

A possible reason for the second result, not tested: CRC is linear, and consecutive keys differ only in their low bits,
so their digests are no random sample of all digests. The seed is a choice of this project, because the paper does not
state one; another seed was not tested.

What follows: 0.18 ns saved per hash is little against a probe of 2.2 ns or more, and the weaker filter costs time for dense
keys. The function is implemented for completeness; the tables stay with `hash64`.
