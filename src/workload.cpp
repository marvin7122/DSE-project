#include "workload.h"

#include <algorithm>  // std::ranges::shuffle
#include <cassert>    // assert
#include <cmath>      // std::llround
#include <random>     // std::mt19937_64, std::uniform_int_distribution
#include <ranges>     // std::views::iota

namespace dse {

//______________________________________________________________________________________
JoinKey get_distinct_key(std::uint64_t key_index) {
  // The output function of SplitMix64 (Steele et al., OOPSLA 2014), applied to the index plus a fixed offset so that
  // index 0 does not map to key 0.
  std::uint64_t mixed_bits = key_index + 0x9E37'79B9'7F4A'7C15ULL;
  mixed_bits = (mixed_bits ^ (mixed_bits >> 30U)) * 0xBF58'476D'1CE4'E5B9ULL;
  mixed_bits = (mixed_bits ^ (mixed_bits >> 27U)) * 0x94D0'49BB'1331'11EBULL;
  return JoinKey{mixed_bits ^ (mixed_bits >> 31U)};
}

//______________________________________________________________________________________
std::vector<BuildTuple> generate_build_tuples(const BuildSideParameters& parameters) {
  const auto [tuple_count, multiplicity, seed] = parameters;
  assert(multiplicity >= 1 && "generate_build_tuples() got multiplicity 0; every key occurs at least once.");
  assert(tuple_count % multiplicity == 0 &&
         "generate_build_tuples() got a tuple count that is not a multiple of the multiplicity; "
         "the paper's 7'207'200 tuples are divisible by every multiplicity from 1 to 16.");

  // Row `r` carries key index `r / multiplicity`, so every key index occurs exactly `multiplicity` times.
  std::vector<BuildTuple> build_tuples{};
  build_tuples.reserve(tuple_count);
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, tuple_count)) {
    build_tuples.push_back(
        BuildTuple{.key = get_distinct_key(row_number / multiplicity), .payload = Payload{row_number}});
  }

  std::mt19937_64 random_generator{seed};
  std::ranges::shuffle(build_tuples, random_generator);
  return build_tuples;
}

//______________________________________________________________________________________
std::vector<JoinKey> generate_probe_keys(const ProbeSideParameters& parameters) {
  const auto [distinct_build_key_count, probe_count, hit_fraction, seed] = parameters;
  assert((hit_fraction >= 0.0 && hit_fraction <= 1.0) && "generate_probe_keys() got a hit fraction outside [0, 1].");
  assert((hit_fraction == 0.0 || distinct_build_key_count >= 1) &&
         "generate_probe_keys() was asked for hits, but the build side has no key to hit.");

  const auto hit_count = static_cast<std::size_t>(std::llround(hit_fraction * static_cast<double>(probe_count)));
  std::mt19937_64 random_generator{seed};

  // Hits: uniformly chosen build key indices. Misses: indices behind the build keys, so they never occur in the
  // build side; drawing them from a range of 2^32 indices keeps misses as scattered as hits.
  std::uniform_int_distribution<std::uint64_t> build_key_index_distribution{0, distinct_build_key_count - 1};
  std::uniform_int_distribution<std::uint64_t> absent_key_offset_distribution{0, (std::uint64_t{1} << 32U) - 1};

  std::vector<JoinKey> probe_keys{};
  probe_keys.reserve(probe_count);
  for ([[maybe_unused]] const std::size_t hit_index : std::views::iota(std::size_t{0}, hit_count)) {
    probe_keys.push_back(get_distinct_key(build_key_index_distribution(random_generator)));
  }
  for ([[maybe_unused]] const std::size_t miss_index : std::views::iota(hit_count, probe_count)) {
    probe_keys.push_back(get_distinct_key(distinct_build_key_count + absent_key_offset_distribution(random_generator)));
  }

  // Interleave hits and misses, so that the branch predictor cannot learn the outcome of the filter test.
  std::ranges::shuffle(probe_keys, random_generator);
  return probe_keys;
}

}  // namespace dse
