#include "workload.h"

#include <algorithm>  // std::max, std::ranges::shuffle, std::ranges::sort, std::ranges::stable_sort, std::upper_bound
#include <cassert>    // assert
#include <cmath>      // std::floor, std::isfinite, std::llround, std::pow
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint64_t
#include <numeric>    // std::accumulate
#include <random>     // std::mt19937_64, std::uniform_int_distribution, std::uniform_real_distribution
#include <ranges>     // std::views::iota
#include <span>       // std::span
#include <unordered_map>  // std::unordered_map
#include <utility>        // std::unreachable
#include <vector>         // std::vector

namespace dse {

namespace {

// Represents a Zipfian distribution over the ranks 1 to `distinct_key_count`.
struct ZipfianRankDistribution {
  std::size_t distinct_key_count{};  // Number of ranks; at least 1.
  double zipf_exponent{};            // Zipf exponent `s`; finite and at least 0.
};

//______________________________________________________________________________________
// Return the normalized Zipfian weights of ranks 1 to `distinct_key_count`: rank `r` gets weight `r^-s / H`,
// where `s` is `zipf_exponent` and `H` is the sum of `r^-s` over all ranks, so that the weights sum to 1.
// Requires: `distinct_key_count >= 1`, and `zipf_exponent` is finite and at least 0.
std::vector<double> compute_zipfian_weights(const ZipfianRankDistribution& rank_distribution) {
  const auto [distinct_key_count, zipf_exponent] = rank_distribution;
  assert(distinct_key_count >= 1 && "compute_zipfian_weights() got no rank to weight.");
  assert((std::isfinite(zipf_exponent) && zipf_exponent >= 0.0) &&
         "compute_zipfian_weights() got a Zipf exponent that is negative or not finite.");

  // `zipfian_weights[r - 1]` = the weight of rank `r`; first the unnormalized `r^-s`, then divided by `H`.
  std::vector<double> zipfian_weights{};
  zipfian_weights.reserve(distinct_key_count);
  double weight_sum = 0.0;  // The normalizer `H`, accumulated while the weights are computed.
  for (const std::size_t rank : std::views::iota(std::size_t{1}, distinct_key_count + 1)) {
    const double unnormalized_weight = std::pow(static_cast<double>(rank), -zipf_exponent);
    zipfian_weights.push_back(unnormalized_weight);
    weight_sum += unnormalized_weight;
  }
  for (double& zipfian_weight : zipfian_weights) {
    zipfian_weight /= weight_sum;
  }
  return zipfian_weights;
}

//______________________________________________________________________________________
// Return one tuple count per rank that sums exactly to `tuple_count`, gives every rank at least one tuple, and
// is non-increasing in rank: one tuple per rank first, then the remaining tuples by largest-remainder
// apportionment over `zipfian_weights` (each rank first receives the floor of its quota, then one extra tuple
// goes to the ranks with the largest fractional remainders, ties to the lower rank). The apportionment is
// non-increasing because the quotas are: a rank whose quota floor equals the floor of a lower rank has the
// smaller remainder, so the rank receives an extra tuple only if the lower rank receives one too.
// Requires: `tuple_count >= zipfian_weights.size()` and `zipfian_weights` is not empty.
std::vector<std::size_t> apportion_zipfian_tuple_counts(std::size_t tuple_count,
                                                        const std::vector<double>& zipfian_weights) {
  assert(!zipfian_weights.empty() && "apportion_zipfian_tuple_counts() got no rank to apportion to.");
  assert(tuple_count >= zipfian_weights.size() &&
         "apportion_zipfian_tuple_counts() got fewer tuples than ranks, so a rank would receive no tuple.");

  const std::size_t distinct_key_count = zipfian_weights.size();
  const std::size_t remaining_tuple_count = tuple_count - distinct_key_count;  // Tuples beyond one per rank.

  // Represents the fractional remainder of one rank, the criterion for the extra tuples.
  struct RankRemainder {
    std::size_t rank_index{};  // The rank minus 1; the tie-break, so that equal remainders prefer the lower rank.
    double remainder{};        // The fractional part of the quota of the rank, in `[0, 1)`.
  };

  // `tuple_counts[r - 1]` = the number of tuples of rank `r`; every rank starts with its one guaranteed tuple.
  std::vector<std::size_t> tuple_counts(distinct_key_count, std::size_t{1});
  std::vector<RankRemainder> rank_remainders{};
  rank_remainders.reserve(distinct_key_count);
  std::size_t apportioned_tuple_count = 0;  // The sum of the quota floors assigned so far.
  for (const std::size_t rank_index : std::views::iota(std::size_t{0}, distinct_key_count)) {
    const double quota = static_cast<double>(remaining_tuple_count) * zipfian_weights[rank_index];
    const auto quota_floor = static_cast<std::size_t>(std::floor(quota));
    tuple_counts[rank_index] += quota_floor;
    apportioned_tuple_count += quota_floor;
    rank_remainders.push_back(RankRemainder{.rank_index = rank_index, .remainder = quota - std::floor(quota)});
  }

  // The quotas sum to `remaining_tuple_count`, so the floors fall short by fewer than one tuple per rank.
  assert(apportioned_tuple_count <= remaining_tuple_count &&
         "apportion_zipfian_tuple_counts() assigned more quota floors than the remaining tuple count.");
  const std::size_t extra_tuple_count = remaining_tuple_count - apportioned_tuple_count;
  assert(extra_tuple_count <= distinct_key_count &&
         "apportion_zipfian_tuple_counts() has more extra tuples than ranks; the weights do not sum to 1.");
  std::ranges::sort(rank_remainders, [](const RankRemainder& left_rank, const RankRemainder& right_rank) {
    if (left_rank.remainder != right_rank.remainder) {
      return left_rank.remainder > right_rank.remainder;
    }
    return left_rank.rank_index < right_rank.rank_index;
  });
  for (const std::size_t extra_index : std::views::iota(std::size_t{0}, extra_tuple_count)) {
    ++tuple_counts[rank_remainders[extra_index].rank_index];
  }

  [[maybe_unused]] const std::size_t assigned_tuple_count =
      std::accumulate(tuple_counts.begin(), tuple_counts.end(), std::size_t{0});  // Read by the assert only.
  assert(assigned_tuple_count == tuple_count &&
         "apportion_zipfian_tuple_counts() returned counts that do not sum to the tuple count.");
  return tuple_counts;
}

}  // namespace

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
         "the paper's 720'720 tuples are divisible by every multiplicity from 1 to 16.");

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

//______________________________________________________________________________________
std::vector<BuildTuple> generate_zipfian_build_tuples(const ZipfianBuildSideParameters& parameters) {
  const auto [tuple_count, distinct_key_count, zipf_exponent, seed] = parameters;
  assert(distinct_key_count >= 1 && "generate_zipfian_build_tuples() got no distinct key to generate.");
  assert(tuple_count >= distinct_key_count &&
         "generate_zipfian_build_tuples() got fewer tuples than distinct keys; every key occurs at least once.");
  assert((std::isfinite(zipf_exponent) && zipf_exponent >= 0.0) &&
         "generate_zipfian_build_tuples() got a Zipf exponent that is negative or not finite.");

  const std::vector<double> zipfian_weights =
      compute_zipfian_weights({.distinct_key_count = distinct_key_count, .zipf_exponent = zipf_exponent});
  // `rank_tuple_counts[r - 1]` = how many tuples carry the key of rank `r`.
  const std::vector<std::size_t> rank_tuple_counts = apportion_zipfian_tuple_counts(tuple_count, zipfian_weights);

  // The tuples of one rank are written one after another before the shuffle, and the payload is the row number
  // in that pre-shuffle order, as in `generate_build_tuples`.
  std::vector<BuildTuple> build_tuples{};
  build_tuples.reserve(tuple_count);
  std::size_t row_number = 0;  // The payload of the next tuple; counts every tuple written so far.
  for (const std::size_t rank_index : std::views::iota(std::size_t{0}, distinct_key_count)) {
    for ([[maybe_unused]] const std::size_t copy_index :
         std::views::iota(std::size_t{0}, rank_tuple_counts[rank_index])) {
      build_tuples.push_back(BuildTuple{.key = get_distinct_key(rank_index), .payload = Payload{row_number}});
      ++row_number;
    }
  }
  assert(row_number == tuple_count && "generate_zipfian_build_tuples() wrote a row count other than tuple_count.");

  std::mt19937_64 random_generator{seed};
  std::ranges::shuffle(build_tuples, random_generator);
  return build_tuples;
}

//______________________________________________________________________________________
std::vector<JoinKey> generate_zipfian_probe_keys(const ZipfianProbeSideParameters& parameters) {
  const auto [distinct_build_key_count, probe_count, hit_fraction, zipf_exponent, popularity_follows_build_frequency,
              seed] = parameters;
  assert(distinct_build_key_count >= 1 && "generate_zipfian_probe_keys() got no build key that a hit can name.");
  assert((hit_fraction >= 0.0 && hit_fraction <= 1.0) &&
         "generate_zipfian_probe_keys() got a hit fraction outside [0, 1].");
  assert((std::isfinite(zipf_exponent) && zipf_exponent >= 0.0) &&
         "generate_zipfian_probe_keys() got a Zipf exponent that is negative or not finite.");

  const auto hit_count = static_cast<std::size_t>(std::llround(hit_fraction * static_cast<double>(probe_count)));

  // `cumulative_weights[r - 1]` = the probability that one hit draws a popularity rank up to `r`.
  const std::vector<double> zipfian_weights =
      compute_zipfian_weights({.distinct_key_count = distinct_build_key_count, .zipf_exponent = zipf_exponent});
  std::vector<double> cumulative_weights{};
  cumulative_weights.reserve(distinct_build_key_count);
  double cumulative_weight = 0.0;  // The sum of the weights of all ranks up to the current rank.
  for (const double zipfian_weight : zipfian_weights) {
    cumulative_weight += zipfian_weight;
    cumulative_weights.push_back(cumulative_weight);
  }
  // Rounding can leave the last cumulative weight below 1; pinning the last weight to 1 keeps every draw of the
  // half-open interval `[0, 1)` inside the ranks.
  cumulative_weights.back() = 1.0;

  std::mt19937_64 random_generator{seed};

  // `build_rank_indices[p - 1]` = the build rank index (rank minus 1) that popularity rank `p` names.
  std::vector<std::size_t> build_rank_indices{};
  build_rank_indices.reserve(distinct_build_key_count);
  for (const std::size_t rank_index : std::views::iota(std::size_t{0}, distinct_build_key_count)) {
    build_rank_indices.push_back(rank_index);
  }
  if (!popularity_follows_build_frequency) {
    // A seeded permutation of the build ranks, drawn before any hit, so that one seed fixes the whole workload.
    std::ranges::shuffle(build_rank_indices, random_generator);
  }

  std::uniform_real_distribution<double> popularity_draw_distribution{0.0, 1.0};
  std::uniform_int_distribution<std::uint64_t> absent_key_offset_distribution{0, (std::uint64_t{1} << 32U) - 1};

  std::vector<JoinKey> probe_keys{};
  probe_keys.reserve(probe_count);
  for ([[maybe_unused]] const std::size_t hit_index : std::views::iota(std::size_t{0}, hit_count)) {
    // Inverse-CDF sampling: the popularity rank is the first rank whose cumulative weight exceeds the draw.
    const double popularity_draw = popularity_draw_distribution(random_generator);
    const auto popularity_rank_index = static_cast<std::size_t>(
        std::upper_bound(cumulative_weights.begin(), cumulative_weights.end(), popularity_draw) -
        cumulative_weights.begin());
    assert(popularity_rank_index < distinct_build_key_count &&
           "generate_zipfian_probe_keys() drew a popularity rank behind the last build rank.");
    probe_keys.push_back(get_distinct_key(build_rank_indices[popularity_rank_index]));
  }
  // Misses: indices behind the build keys, as in `generate_probe_keys`.
  for ([[maybe_unused]] const std::size_t miss_index : std::views::iota(hit_count, probe_count)) {
    probe_keys.push_back(get_distinct_key(distinct_build_key_count + absent_key_offset_distribution(random_generator)));
  }

  // Interleave hits and misses, so that the branch predictor cannot learn the outcome of the filter test.
  std::ranges::shuffle(probe_keys, random_generator);
  return probe_keys;
}

//______________________________________________________________________________________
std::vector<BuildTuple> generate_heavy_hitter_build_tuples(const HeavyHitterBuildSideParameters& parameters) {
  const auto [tuple_count, heavy_key_tuple_count, seed] = parameters;
  assert(heavy_key_tuple_count >= 1 && "generate_heavy_hitter_build_tuples() got a heavy key with no tuple.");
  assert(heavy_key_tuple_count <= tuple_count &&
         "generate_heavy_hitter_build_tuples() got more heavy-key tuples than tuples in total.");

  // Before the shuffle, the first `heavy_key_tuple_count` rows carry key index 0 and every later row carries a
  // key index that no other row carries; the payload is the row number in that order, as in
  // `generate_build_tuples`.
  std::vector<BuildTuple> build_tuples{};
  build_tuples.reserve(tuple_count);
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, tuple_count)) {
    const std::size_t key_index = row_number < heavy_key_tuple_count ? 0 : row_number - heavy_key_tuple_count + 1;
    build_tuples.push_back(BuildTuple{.key = get_distinct_key(key_index), .payload = Payload{row_number}});
  }

  std::mt19937_64 random_generator{seed};
  std::ranges::shuffle(build_tuples, random_generator);
  return build_tuples;
}

//______________________________________________________________________________________
std::size_t count_most_frequent_key_tuples(std::span<const BuildTuple> build_tuples) {
  // `tuple_counts[k]` = number of tuples seen so far that carry key `k`.
  std::unordered_map<std::uint64_t, std::size_t> tuple_counts{};
  std::size_t largest_tuple_count = 0;
  for (const BuildTuple& tuple : build_tuples) {
    largest_tuple_count = std::max(largest_tuple_count, ++tuple_counts[tuple.key.bits]);
  }
  assert(largest_tuple_count <= build_tuples.size() && "A key was counted more often than there are tuples.");
  return largest_tuple_count;
}

//______________________________________________________________________________________
std::vector<BuildTuple> arrange_build_tuples(std::vector<BuildTuple> shuffled_build_tuples,
                                             BuildInputOrder input_order) {
  // No precondition check: whether an order is random cannot be decided from one input.
  switch (input_order) {
    case BuildInputOrder::kShuffled:
      return shuffled_build_tuples;
    case BuildInputOrder::kSortedByKey:
      std::ranges::stable_sort(shuffled_build_tuples, {}, [](const BuildTuple& tuple) { return tuple.key.bits; });
      return shuffled_build_tuples;
    case BuildInputOrder::kGroupedByKey: {
      // `first_appearance_ranks[k]` = number of distinct keys that appear before key `k` in the input. Sorting by
      // this rank makes equal keys adjacent and keeps the random order of the keys.
      std::unordered_map<std::uint64_t, std::size_t> first_appearance_ranks{};
      first_appearance_ranks.reserve(shuffled_build_tuples.size());
      for (const BuildTuple& tuple : shuffled_build_tuples) {
        first_appearance_ranks.try_emplace(tuple.key.bits, first_appearance_ranks.size());
      }
      std::ranges::stable_sort(shuffled_build_tuples, {}, [&first_appearance_ranks](const BuildTuple& tuple) {
        return first_appearance_ranks.at(tuple.key.bits);
      });
      return shuffled_build_tuples;
    }
  }
  assert(false && "arrange_build_tuples() got a value that is no enumerator of BuildInputOrder.");
  std::unreachable();
}

//______________________________________________________________________________________
std::vector<ProbeTuple> generate_probe_tuples(const ProbeSideParameters& parameters) {
  // The keys come from `generate_probe_keys`, so that the probe tuples of a join benchmark hit and miss exactly
  // like the probe keys of the count-only benchmarks with the same parameters.
  const std::vector<JoinKey> probe_keys = generate_probe_keys(parameters);
  // `probe_tuples[r]` = the probe tuple of row `r`: the r-th probe key with row number `r` as payload.
  std::vector<ProbeTuple> probe_tuples{};
  probe_tuples.reserve(probe_keys.size());
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, probe_keys.size())) {
    probe_tuples.push_back(ProbeTuple{.key = probe_keys[row_number], .payload = Payload{row_number}});
  }
  return probe_tuples;
}

}  // namespace dse
