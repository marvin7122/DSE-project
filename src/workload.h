#ifndef DSE_WORKLOAD_H
#define DSE_WORKLOAD_H

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t, std::uint8_t
#include <span>     // std::span
#include <vector>   // std::vector

#include "join_tuple.h"  // dse::BuildTuple, dse::JoinKey, dse::ProbeTuple

namespace dse {

// Represents the parameters of a generated build side.
struct BuildSideParameters {
  std::size_t tuple_count{};    // Number of build tuples; a multiple of `multiplicity`.
  std::size_t multiplicity{1};  // Number of tuples per distinct key, at least 1.
  std::uint64_t seed{};         // Seed of the random tuple order.
};

// Represents the parameters of a generated probe side.
struct ProbeSideParameters {
  std::size_t distinct_build_key_count{};  // Number of distinct keys on the build side; at least 1 if any probe hits.
  std::size_t probe_count{};               // Number of probe keys.
  double hit_fraction{};                   // Share of probe keys that find a join partner, in `[0, 1]`.
  std::uint64_t seed{};                    // Seed of the random key choice and order.
};

// Represents the parameters of a generated build side whose key frequencies follow a Zipfian distribution.
struct ZipfianBuildSideParameters {
  std::size_t tuple_count{};         // Number of build tuples; at least `distinct_key_count`.
  std::size_t distinct_key_count{};  // Number of distinct keys; at least 1.
  double zipf_exponent{};            // Zipf exponent `s`, at least 0; 0 gives uniform key frequencies.
  std::uint64_t seed{};              // Seed of the random tuple order.
};

// Represents the parameters of a generated probe side whose hit popularity follows a Zipfian distribution.
struct ZipfianProbeSideParameters {
  std::size_t distinct_build_key_count{};  // Number of distinct keys on the build side; at least 1.
  std::size_t probe_count{};               // Number of probe keys.
  double hit_fraction{};                   // Share of probe keys that find a join partner, in `[0, 1]`.
  double zipf_exponent{};                  // Zipf exponent `s`, at least 0; 0 gives uniform hit popularity.
  // Whether probe popularity rank `r` names build rank `r`; if `false`, a seeded permutation decouples the ranks.
  bool popularity_follows_build_frequency{true};
  std::uint64_t seed{};  // Seed of the random key choice, rank permutation and order.
};

// Represents the parameters of a generated build side with a single heavy-hitter key.
struct HeavyHitterBuildSideParameters {
  std::size_t tuple_count{};            // Number of build tuples; at least `heavy_key_tuple_count`.
  std::size_t heavy_key_tuple_count{};  // Number of tuples that carry the heavy-hitter key; at least 1.
  std::uint64_t seed{};                 // Seed of the random tuple order.
};

// Represents the order in which the tuples of a build side arrive at the table.
enum class BuildInputOrder : std::uint8_t {
  kShuffled,      // The random order of the generators.
  kSortedByKey,   // Ascending by key, as from a scan of a table that is clustered on the join key.
  kGroupedByKey,  // Equal keys adjacent and the keys in random order, as from a grouped but unsorted input.
};

//______________________________________________________________________________________________________________________
// Return the build key with index `key_index`, so that every index names a different key.
//
// The key is the SplitMix64 finalizer of the index: a bijection on 64-bit words (xor-shifts and multiplications by
// odd constants are invertible), so different indices always give different keys, while the keys look random to the
// hash function. Build keys use the indices `0` to `distinct key count - 1`; absent probe keys use larger indices.
[[nodiscard]] JoinKey get_distinct_key(std::uint64_t key_index);

//______________________________________________________________________________________________________________________
// Return the build side of the paper's microbenchmarks: `tuple_count` tuples over `tuple_count / multiplicity`
// distinct keys, each key exactly `multiplicity` times, with the row number as payload, in random order.
//
// Random order makes the chained table's chains jump through memory, as they do when tuples arrive from a scan;
// sorted input would place the tuples of one chain next to each other and hide the cost of chaining.
// Requires: `multiplicity >= 1` and `tuple_count` is a multiple of `multiplicity`.
[[nodiscard]] std::vector<BuildTuple> generate_build_tuples(const BuildSideParameters& parameters);

//______________________________________________________________________________________________________________________
// Return `probe_count` probe keys in random order, of which exactly `round(hit_fraction * probe_count)` are build
// keys (drawn uniformly from the `distinct_build_key_count` build keys) and the rest are keys absent from the build
// side. `hit_fraction` is the share of probes that find a join partner, the paper's "selectivity" axis of Figure 5.
// Requires: `0 <= hit_fraction <= 1`, and `distinct_build_key_count >= 1` when `hit_fraction > 0`.
[[nodiscard]] std::vector<JoinKey> generate_probe_keys(const ProbeSideParameters& parameters);

//______________________________________________________________________________________________________________________
// Return `tuple_count` tuples over `distinct_key_count` keys whose tuple counts are non-increasing in rank and sum
// exactly to `tuple_count`, with the row number as payload, in random order. Rank `r` (from 1 to the distinct key
// count) names the key `get_distinct_key(r - 1)` and carries weight `r^-s / H`, where `s` is `zipf_exponent` and
// `H` is the sum of `r^-s` over all ranks. Every key receives one tuple first; the remaining
// `tuple_count - distinct_key_count` tuples are split by deterministic largest-remainder apportionment over the
// weights (ties go to the lower rank), so that every distinct key occurs at least once and exponent 0 gives counts
// that differ by at most one tuple.
// Requires: `distinct_key_count >= 1`, `tuple_count >= distinct_key_count`, and `zipf_exponent` is finite and
// at least 0.
[[nodiscard]] std::vector<BuildTuple> generate_zipfian_build_tuples(const ZipfianBuildSideParameters& parameters);

//______________________________________________________________________________________________________________________
// Return `probe_count` probe keys in random order, of which exactly `round(hit_fraction * probe_count)` are build
// keys and the rest are keys absent from the build side. Each hit draws a popularity rank by inverse-CDF sampling
// over the Zipfian weights `r^-s / H` (rank `r` from 1 to `distinct_build_key_count`); generation is untimed, so
// the precomputed CDF costs nothing in a benchmark. If `popularity_follows_build_frequency` holds, popularity
// rank `r` names the key `get_distinct_key(r - 1)`, the rank order of `generate_zipfian_build_tuples`; otherwise
// a seeded permutation of the ranks decouples probe popularity from build frequency. Misses use key indices at
// or behind `distinct_build_key_count`, as in `generate_probe_keys`.
// Requires: `distinct_build_key_count >= 1`, `0 <= hit_fraction <= 1`, and `zipf_exponent` is finite and at
// least 0.
[[nodiscard]] std::vector<JoinKey> generate_zipfian_probe_keys(const ZipfianProbeSideParameters& parameters);

//______________________________________________________________________________________________________________________
// Return `tuple_count` tuples whose heavy-hitter key `get_distinct_key(0)` occurs exactly
// `heavy_key_tuple_count` times and whose remaining tuples carry the distinct keys `get_distinct_key(1)` to
// `get_distinct_key(tuple_count - heavy_key_tuple_count)` once each, with the row number as payload, in random
// order. The heavy count is an exact tuple count, not a fraction, so that tests can demand the exact count.
// Requires: `heavy_key_tuple_count >= 1` and `heavy_key_tuple_count <= tuple_count`.
[[nodiscard]] std::vector<BuildTuple> generate_heavy_hitter_build_tuples(
    const HeavyHitterBuildSideParameters& parameters);

//______________________________________________________________________________________________________________________
// Return the number of tuples that carry the most frequent key of `build_tuples`, or 0 for an empty build side.
[[nodiscard]] std::size_t count_most_frequent_key_tuples(std::span<const BuildTuple> build_tuples);

//______________________________________________________________________________________________________________________
// Return the tuples of `shuffled_build_tuples` in the order `input_order`, so that a benchmark can vary the arrival
// order while keys and payloads stay the same. Tuples with equal keys keep their relative order. `kGroupedByKey`
// orders the keys by their first appearance, which is random because the generators shuffle their output.
// Requires: `shuffled_build_tuples` is in random order; `kShuffled` returns it unchanged.
[[nodiscard]] std::vector<BuildTuple> arrange_build_tuples(std::vector<BuildTuple> shuffled_build_tuples,
                                                           BuildInputOrder input_order);

//______________________________________________________________________________________________________________________
// Return the probe tuples of `generate_probe_keys` for the same `parameters`, with the row number as payload, so
// that a join output names the probe row of every match and a test oracle can verify the exact payload pairs.
// Requires: the same requirements as `generate_probe_keys`.
[[nodiscard]] std::vector<ProbeTuple> generate_probe_tuples(const ProbeSideParameters& parameters);

}  // namespace dse

#endif  // DSE_WORKLOAD_H
