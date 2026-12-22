#include "workload.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <algorithm>      // std::ranges::count_if, std::ranges::is_sorted, std::ranges::max_element
#include <cstddef>        // std::ptrdiff_t, std::size_t
#include <cstdint>        // std::uint64_t
#include <functional>     // std::ranges::greater
#include <map>            // std::map
#include <numeric>        // std::accumulate
#include <ranges>         // std::ranges::distance, std::views::chunk_by, std::views::iota
#include <span>           // std::span
#include <unordered_set>  // std::unordered_set
#include <vector>         // std::vector

namespace {

using dse::BuildInputOrder;
using dse::BuildTuple;
using dse::get_distinct_key;
using dse::JoinKey;
using ::testing::_;
using ::testing::Each;
using ::testing::Ge;
using ::testing::Pair;
using ::testing::UnorderedElementsAreArray;

//______________________________________________________________________________________
// Return the tuple count of every build rank: element `r` holds how often `get_distinct_key(r)` occurs in
// `build_tuples`, so that a test can check the counts in rank order instead of in key order.
std::vector<std::size_t> get_rank_tuple_counts(std::span<const BuildTuple> build_tuples,
                                               std::size_t distinct_key_count) {
  std::map<std::uint64_t, std::size_t> key_counts{};  // `key_counts[k]` = how often key `k` occurs.
  for (const BuildTuple& build_tuple : build_tuples) {
    ++key_counts[build_tuple.key.bits];
  }
  std::vector<std::size_t> rank_tuple_counts{};
  rank_tuple_counts.reserve(distinct_key_count);
  for (const std::size_t rank_index : std::views::iota(std::size_t{0}, distinct_key_count)) {
    rank_tuple_counts.push_back(key_counts[get_distinct_key(rank_index).bits]);
  }
  return rank_tuple_counts;
}

//______________________________________________________________________________________
// Return how often `probe_key` occurs in `probe_keys`, so that a test can state the popularity of one rank.
std::size_t count_probe_key(std::span<const JoinKey> probe_keys, JoinKey probe_key) {
  std::size_t probe_key_count = 0;
  for (const JoinKey candidate_key : probe_keys) {
    if (candidate_key == probe_key) {
      ++probe_key_count;
    }
  }
  return probe_key_count;
}

//______________________________________________________________________________________
// Intent: different key indices give different keys, so that a workload's distinct key count is exact.
TEST(Workload, distinctKeyIndicesGiveDistinctKeys) {
  constexpr std::uint64_t kKeyCount = 1'000'000;
  std::unordered_set<std::uint64_t> seen_keys{};
  for (const std::size_t key_index : std::views::iota(std::size_t{0}, kKeyCount)) {
    seen_keys.insert(get_distinct_key(key_index).bits);
  }
  EXPECT_EQ(seen_keys.size(), kKeyCount);
}

//______________________________________________________________________________________
// Intent: every build key occurs exactly `multiplicity` times, and every row number occurs once as payload.
TEST(Workload, buildTuplesHaveExactMultiplicity) {
  constexpr std::size_t kTupleCount = 7'200;
  constexpr std::size_t kMultiplicity = 6;
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = kTupleCount, .multiplicity = kMultiplicity, .seed = 1});
  ASSERT_EQ(build_tuples.size(), kTupleCount);

  std::map<std::uint64_t, std::size_t> key_counts{};  // `key_counts[k]` = how often key `k` occurs.
  std::unordered_set<std::uint64_t> seen_payloads{};
  for (const BuildTuple& build_tuple : build_tuples) {
    ++key_counts[build_tuple.key.bits];
    seen_payloads.insert(build_tuple.payload.bits);
  }
  EXPECT_EQ(key_counts.size(), kTupleCount / kMultiplicity);
  for (const auto& [key, key_count] : key_counts) {
    EXPECT_EQ(key_count, kMultiplicity) << "key " << key;
  }
  EXPECT_EQ(seen_payloads.size(), kTupleCount);
}

//______________________________________________________________________________________
// Intent: exactly `round(hit_fraction * probe_count)` probe keys are build keys, and all others are absent.
TEST(Workload, probeKeysHitExactFraction) {
  constexpr std::size_t kDistinctKeyCount = 1'000;
  constexpr std::size_t kProbeCount = 10'000;
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = kDistinctKeyCount, .multiplicity = 1, .seed = 1});
  std::unordered_set<std::uint64_t> build_keys{};
  for (const BuildTuple& build_tuple : build_tuples) {
    build_keys.insert(build_tuple.key.bits);
  }

  for (const double hit_fraction : {0.0, 0.3, 1.0}) {
    const std::vector<JoinKey> probe_keys = dse::generate_probe_keys({.distinct_build_key_count = kDistinctKeyCount,
                                                                      .probe_count = kProbeCount,
                                                                      .hit_fraction = hit_fraction,
                                                                      .seed = 2});
    ASSERT_EQ(probe_keys.size(), kProbeCount);
    std::size_t hit_count = 0;
    for (const JoinKey probe_key : probe_keys) {
      if (build_keys.contains(probe_key.bits)) {
        ++hit_count;
      }
    }
    EXPECT_EQ(hit_count, static_cast<std::size_t>(hit_fraction * kProbeCount)) << "hit fraction " << hit_fraction;
  }
}

//______________________________________________________________________________________
// Intent: the Zipfian build holds exactly `tuple_count` tuples over exactly `distinct_key_count` keys, every key
// at least once, rank counts non-increasing, and every row number once as payload.
TEST(Workload, zipfianBuildCountsSumExactAndAreNonIncreasing) {
  constexpr std::size_t kTupleCount = 10'000;
  constexpr std::size_t kDistinctKeyCount = 100;
  const std::vector<BuildTuple> build_tuples = dse::generate_zipfian_build_tuples(
      {.tuple_count = kTupleCount, .distinct_key_count = kDistinctKeyCount, .zipf_exponent = 0.99, .seed = 1});
  ASSERT_EQ(build_tuples.size(), kTupleCount);

  const std::vector<std::size_t> rank_tuple_counts = get_rank_tuple_counts(build_tuples, kDistinctKeyCount);
  EXPECT_EQ(std::accumulate(rank_tuple_counts.begin(), rank_tuple_counts.end(), std::size_t{0}), kTupleCount);
  EXPECT_THAT(rank_tuple_counts, Each(Ge(1U)));
  EXPECT_TRUE(std::ranges::is_sorted(rank_tuple_counts, std::ranges::greater{}));

  std::unordered_set<std::uint64_t> seen_keys{};
  std::unordered_set<std::uint64_t> seen_payloads{};
  for (const BuildTuple& build_tuple : build_tuples) {
    seen_keys.insert(build_tuple.key.bits);
    seen_payloads.insert(build_tuple.payload.bits);
  }
  EXPECT_EQ(seen_keys.size(), kDistinctKeyCount);
  EXPECT_EQ(seen_payloads.size(), kTupleCount);
}

//______________________________________________________________________________________
// Intent: Zipf exponent 0 is the uniform workload, so every rank count lies within one tuple of every other.
TEST(Workload, zipfianBuildExponentZeroIsUniformWithinOneTuple) {
  constexpr std::size_t kTupleCount = 10'007;
  constexpr std::size_t kDistinctKeyCount = 100;
  const std::vector<BuildTuple> build_tuples = dse::generate_zipfian_build_tuples(
      {.tuple_count = kTupleCount, .distinct_key_count = kDistinctKeyCount, .zipf_exponent = 0.0, .seed = 1});
  const std::vector<std::size_t> rank_tuple_counts = get_rank_tuple_counts(build_tuples, kDistinctKeyCount);
  // 10'007 tuples over 100 keys with equal weights: every count is 100 or 101.
  for (const std::size_t rank_tuple_count : rank_tuple_counts) {
    EXPECT_GE(rank_tuple_count, 100U);
    EXPECT_LE(rank_tuple_count, 101U);
  }
}

//______________________________________________________________________________________
// Intent: the top rank receives its largest-remainder apportionment. With 2 ranks and exponent 1, `H = 1 + 1/2`,
// so rank 1 has weight `1 / H = 2/3`; the 100 tuples beyond one per rank give rank 1 quota `66.66...`, floor 66
// plus the single extra tuple for the largest remainder, and rank 2 quota `33.33...`, floor 33.
TEST(Workload, zipfianBuildTopKeyCountEqualsApportionment) {
  const std::vector<BuildTuple> build_tuples = dse::generate_zipfian_build_tuples(
      {.tuple_count = 102, .distinct_key_count = 2, .zipf_exponent = 1.0, .seed = 1});
  const std::vector<std::size_t> rank_tuple_counts = get_rank_tuple_counts(build_tuples, 2);
  ASSERT_EQ(rank_tuple_counts.size(), 2U);
  EXPECT_EQ(rank_tuple_counts[0], 68U);  // One guaranteed tuple plus 67 apportioned tuples.
  EXPECT_EQ(rank_tuple_counts[1], 34U);  // One guaranteed tuple plus 33 apportioned tuples.
}

//______________________________________________________________________________________
// Intent: exactly `round(hit_fraction * probe_count)` Zipfian probe keys are build keys under both rank modes,
// and all others are absent.
TEST(Workload, zipfianProbeKeysHitExactFraction) {
  constexpr std::size_t kDistinctKeyCount = 1'000;
  constexpr std::size_t kProbeCount = 10'000;
  std::unordered_set<std::uint64_t> build_keys{};
  for (const std::size_t rank_index : std::views::iota(std::size_t{0}, kDistinctKeyCount)) {
    build_keys.insert(get_distinct_key(rank_index).bits);
  }

  for (const bool popularity_follows_build_frequency : {true, false}) {
    for (const double hit_fraction : {0.0, 0.3, 1.0}) {
      const std::vector<JoinKey> probe_keys =
          dse::generate_zipfian_probe_keys({.distinct_build_key_count = kDistinctKeyCount,
                                            .probe_count = kProbeCount,
                                            .hit_fraction = hit_fraction,
                                            .zipf_exponent = 0.99,
                                            .popularity_follows_build_frequency = popularity_follows_build_frequency,
                                            .seed = 2});
      ASSERT_EQ(probe_keys.size(), kProbeCount);
      const auto hit_count = std::ranges::count_if(
          probe_keys, [&build_keys](JoinKey probe_key) { return build_keys.contains(probe_key.bits); });
      EXPECT_EQ(hit_count, static_cast<std::ptrdiff_t>(hit_fraction * kProbeCount))
          << "hit fraction " << hit_fraction << ", aligned " << popularity_follows_build_frequency;
    }
  }
}

//______________________________________________________________________________________
// Intent: aligned popularity concentrates the hits on build rank 1, while the seeded rank permutation of the
// independent mode moves that concentration to another build key. Both seeds are fixed, so the comparison is
// deterministic; the assertions state the ordering, not a statistical estimate.
TEST(Workload, zipfianProbeAlignedModeConcentratesOnRankOne) {
  constexpr std::size_t kDistinctKeyCount = 100;
  constexpr std::size_t kProbeCount = 20'000;
  constexpr double kZipfExponent = 1.5;
  const std::vector<JoinKey> aligned_probe_keys =
      dse::generate_zipfian_probe_keys({.distinct_build_key_count = kDistinctKeyCount,
                                        .probe_count = kProbeCount,
                                        .hit_fraction = 1.0,
                                        .zipf_exponent = kZipfExponent,
                                        .popularity_follows_build_frequency = true,
                                        .seed = 3});
  const std::vector<JoinKey> independent_probe_keys =
      dse::generate_zipfian_probe_keys({.distinct_build_key_count = kDistinctKeyCount,
                                        .probe_count = kProbeCount,
                                        .hit_fraction = 1.0,
                                        .zipf_exponent = kZipfExponent,
                                        .popularity_follows_build_frequency = false,
                                        .seed = 3});

  const JoinKey rank_one_key = get_distinct_key(0);
  const std::size_t aligned_rank_one_count = count_probe_key(aligned_probe_keys, rank_one_key);
  const std::size_t independent_rank_one_count = count_probe_key(independent_probe_keys, rank_one_key);
  EXPECT_GT(aligned_rank_one_count, kProbeCount / 4);  // Rank 1 alone draws more than a quarter of all hits.
  EXPECT_GT(aligned_rank_one_count, 4 * independent_rank_one_count);

  // In aligned mode no other build key is probed as often as rank 1.
  std::map<std::uint64_t, std::size_t> aligned_key_counts{};  // `aligned_key_counts[k]` = probes for key `k`.
  for (const JoinKey probe_key : aligned_probe_keys) {
    ++aligned_key_counts[probe_key.bits];
  }
  const auto most_probed_key = std::ranges::max_element(
      aligned_key_counts,
      [](const auto& left_entry, const auto& right_entry) { return left_entry.second < right_entry.second; });
  ASSERT_NE(most_probed_key, aligned_key_counts.end());
  EXPECT_EQ(most_probed_key->first, rank_one_key.bits);
  EXPECT_EQ(most_probed_key->second, aligned_rank_one_count);
}

//______________________________________________________________________________________
// Intent: the heavy-hitter build carries the heavy key exactly `heavy_key_tuple_count` times, every other key
// exactly once, and every row number once as payload.
TEST(Workload, heavyHitterBuildHasExactHeavyKeyCountAndUniqueOtherKeys) {
  constexpr std::size_t kTupleCount = 1'000;
  constexpr std::size_t kHeavyKeyTupleCount = 137;
  const std::vector<BuildTuple> build_tuples = dse::generate_heavy_hitter_build_tuples(
      {.tuple_count = kTupleCount, .heavy_key_tuple_count = kHeavyKeyTupleCount, .seed = 1});
  ASSERT_EQ(build_tuples.size(), kTupleCount);

  std::map<std::uint64_t, std::size_t> key_counts{};  // `key_counts[k]` = how often key `k` occurs.
  std::unordered_set<std::uint64_t> seen_payloads{};
  for (const BuildTuple& build_tuple : build_tuples) {
    ++key_counts[build_tuple.key.bits];
    seen_payloads.insert(build_tuple.payload.bits);
  }
  EXPECT_EQ(key_counts.size(), kTupleCount - kHeavyKeyTupleCount + 1);
  EXPECT_EQ(key_counts[get_distinct_key(0).bits], kHeavyKeyTupleCount);
  key_counts.erase(get_distinct_key(0).bits);
  EXPECT_THAT(key_counts, Each(Pair(_, 1U)));
  EXPECT_EQ(seen_payloads.size(), kTupleCount);
}

//______________________________________________________________________________________
// Intent: every skewed generator is a function of its seed alone, so that a benchmark run can be reproduced.
TEST(Workload, skewedGeneratorsWithSameSeedGiveIdenticalOutput) {
  const dse::ZipfianBuildSideParameters zipfian_build_parameters{
      .tuple_count = 1'000, .distinct_key_count = 50, .zipf_exponent = 0.99, .seed = 7};
  EXPECT_EQ(dse::generate_zipfian_build_tuples(zipfian_build_parameters),
            dse::generate_zipfian_build_tuples(zipfian_build_parameters));

  const dse::ZipfianProbeSideParameters zipfian_probe_parameters{.distinct_build_key_count = 50,
                                                                 .probe_count = 1'000,
                                                                 .hit_fraction = 0.5,
                                                                 .zipf_exponent = 0.99,
                                                                 .popularity_follows_build_frequency = false,
                                                                 .seed = 7};
  EXPECT_EQ(dse::generate_zipfian_probe_keys(zipfian_probe_parameters),
            dse::generate_zipfian_probe_keys(zipfian_probe_parameters));

  const dse::HeavyHitterBuildSideParameters heavy_hitter_parameters{
      .tuple_count = 1'000, .heavy_key_tuple_count = 100, .seed = 7};
  EXPECT_EQ(dse::generate_heavy_hitter_build_tuples(heavy_hitter_parameters),
            dse::generate_heavy_hitter_build_tuples(heavy_hitter_parameters));
}

//______________________________________________________________________________________
// Intent: every input order holds the same tuples, so that a benchmark over the orders varies only the arrival order.
TEST(BuildInputOrder, everyOrderHoldsTheSameTuples) {
  const std::vector<BuildTuple> shuffled_tuples =
      dse::generate_build_tuples({.tuple_count = 960, .multiplicity = 8, .seed = 7});
  EXPECT_EQ(dse::arrange_build_tuples(shuffled_tuples, BuildInputOrder::kShuffled), shuffled_tuples);
  EXPECT_THAT(dse::arrange_build_tuples(shuffled_tuples, BuildInputOrder::kSortedByKey),
              UnorderedElementsAreArray(shuffled_tuples));
  EXPECT_THAT(dse::arrange_build_tuples(shuffled_tuples, BuildInputOrder::kGroupedByKey),
              UnorderedElementsAreArray(shuffled_tuples));
}

//______________________________________________________________________________________
// Intent: the count belongs to the most frequent key, not to the first key or to all tuples.
TEST(CountMostFrequentKeyTuples, countsOnlyTheHeavyKey) {
  EXPECT_EQ(dse::count_most_frequent_key_tuples({}), 0U);
  EXPECT_EQ(dse::count_most_frequent_key_tuples(dse::generate_heavy_hitter_build_tuples(
                {.tuple_count = 1'000, .heavy_key_tuple_count = 100, .seed = 7})),
            100U);
}

//______________________________________________________________________________________
// Intent: `kSortedByKey` gives ascending keys.
TEST(BuildInputOrder, sortedOrderHasAscendingKeys) {
  const std::vector<BuildTuple> sorted_tuples = dse::arrange_build_tuples(
      dse::generate_build_tuples({.tuple_count = 960, .multiplicity = 8, .seed = 7}), BuildInputOrder::kSortedByKey);
  EXPECT_TRUE(std::ranges::is_sorted(sorted_tuples, {}, [](const BuildTuple& tuple) { return tuple.key.bits; }));
}

//______________________________________________________________________________________
// Intent: `kGroupedByKey` puts equal keys next to each other but does not sort the keys, so that it differs from
// `kSortedByKey`.
TEST(BuildInputOrder, groupedOrderHasOneRunPerKeyInUnsortedKeyOrder) {
  const std::vector<BuildTuple> grouped_tuples = dse::arrange_build_tuples(
      dse::generate_build_tuples({.tuple_count = 960, .multiplicity = 8, .seed = 7}), BuildInputOrder::kGroupedByKey);
  // Every run of equal keys has the full multiplicity exactly if no key has a second run.
  std::vector<std::size_t> run_lengths{};
  for (const auto& equal_key_run :
       grouped_tuples | std::views::chunk_by(
                            [](const BuildTuple& left, const BuildTuple& right) { return left.key == right.key; })) {
    run_lengths.push_back(static_cast<std::size_t>(std::ranges::distance(equal_key_run)));
  }
  EXPECT_EQ(run_lengths, std::vector<std::size_t>(960 / 8, 8));
  EXPECT_FALSE(std::ranges::is_sorted(grouped_tuples, {}, [](const BuildTuple& tuple) { return tuple.key.bits; }));
}

}  // namespace
