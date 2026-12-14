#include "workload.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <cstddef>        // std::size_t
#include <cstdint>        // std::uint64_t
#include <map>            // std::map
#include <ranges>         // std::views::iota
#include <unordered_set>  // std::unordered_set
#include <vector>         // std::vector

namespace {

using dse::BuildTuple;
using dse::get_distinct_key;
using dse::JoinKey;
using ::testing::Each;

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

}  // namespace
