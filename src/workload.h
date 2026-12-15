#ifndef DSE_WORKLOAD_H
#define DSE_WORKLOAD_H

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <vector>   // std::vector

#include "join_tuple.h"  // dse::BuildTuple, dse::JoinKey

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

}  // namespace dse

#endif  // DSE_WORKLOAD_H
