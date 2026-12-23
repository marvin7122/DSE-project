#include "storage_choice.h"  // dse::AutomaticStorageTable, dse::ProbeEstimate, dse::choose_storage

#include <gtest/gtest.h>  // TEST, EXPECT_EQ, ASSERT_TRUE

#include <cstddef>  // std::size_t
#include <limits>   // std::numeric_limits
#include <ranges>   // std::views::iota
#include <utility>  // std::pair
#include <vector>   // std::vector

#include "join_tuple.h"  // dse::SizedBuildTuple, dse::JoinKey, dse::Payload

namespace {

using dse::JoinKey;
using dse::ProbeEstimate;
using dse::StorageChoice;
using CreateError = dse::ProbeEstimate::CreateError;

//______________________________________________________________________________________
// Intent: `create` accepts the limits of every range and names the first illegal value.
TEST(StorageChoice, estimateRejectsIllegalValues) {
  constexpr double kNotANumber = std::numeric_limits<double>::quiet_NaN();
  EXPECT_TRUE(
      ProbeEstimate::create({.probes_per_build_tuple = 0.0, .hit_fraction = 0.0, .matches_per_hit = 1.0}).has_value());
  EXPECT_TRUE(ProbeEstimate::create({.probes_per_build_tuple = 16.0, .hit_fraction = 1.0, .matches_per_hit = 16.0})
                  .has_value());
  EXPECT_EQ(
      ProbeEstimate::create({.probes_per_build_tuple = -1.0, .hit_fraction = 2.0, .matches_per_hit = 0.0}).error(),
      CreateError::kIllegalProbeCount);
  EXPECT_EQ(ProbeEstimate::create({.probes_per_build_tuple = kNotANumber, .hit_fraction = 0.5, .matches_per_hit = 1.0})
                .error(),
            CreateError::kIllegalProbeCount);
  EXPECT_EQ(ProbeEstimate::create({.probes_per_build_tuple = 1.0, .hit_fraction = 1.1, .matches_per_hit = 0.0}).error(),
            CreateError::kIllegalHitFraction);
  EXPECT_EQ(ProbeEstimate::create({.probes_per_build_tuple = 1.0, .hit_fraction = 0.5, .matches_per_hit = 0.9}).error(),
            CreateError::kIllegalMatchCount);
}

//______________________________________________________________________________________
// Intent: without probes linking always wins, and the number of probes that justifies the copy grows with the tuple
// size, as experiment 015 calculated: 0.3 probes for 32 bytes and 9.2 for 256 bytes.
TEST(StorageChoice, copyNeedsEnoughProbes) {
  const auto no_probes =
      ProbeEstimate::create({.probes_per_build_tuple = 0.0, .hit_fraction = 1.0, .matches_per_hit = 1.0});
  const auto one_probe =
      ProbeEstimate::create({.probes_per_build_tuple = 1.0, .hit_fraction = 1.0, .matches_per_hit = 1.0});
  const auto ten_probes =
      ProbeEstimate::create({.probes_per_build_tuple = 10.0, .hit_fraction = 1.0, .matches_per_hit = 1.0});
  ASSERT_TRUE(no_probes.has_value() && one_probe.has_value() && ten_probes.has_value());
  EXPECT_EQ(dse::choose_storage<32>(*no_probes), StorageChoice::kLinked);
  EXPECT_EQ(dse::choose_storage<32>(*one_probe), StorageChoice::kCopied);
  EXPECT_EQ(dse::choose_storage<256>(*one_probe), StorageChoice::kLinked);
  EXPECT_EQ(dse::choose_storage<256>(*ten_probes), StorageChoice::kCopied);
}

//______________________________________________________________________________________
// Intent: the table finds every tuple with both storages.
TEST(StorageChoice, bothStoragesFindEveryTuple) {
  constexpr std::size_t kTupleCount = 5'000;
  std::vector<dse::SizedBuildTuple<64>> build_tuples(kTupleCount);
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, kTupleCount)) {
    build_tuples[row_number].key = JoinKey{row_number};
    build_tuples[row_number].payload = dse::Payload{row_number};
  }
  for (const auto& [probes_per_build_tuple, expected_storage] :
       {std::pair{0.0, StorageChoice::kLinked}, std::pair{16.0, StorageChoice::kCopied}}) {
    const auto estimate = ProbeEstimate::create(
        {.probes_per_build_tuple = probes_per_build_tuple, .hit_fraction = 1.0, .matches_per_hit = 1.0});
    ASSERT_TRUE(estimate.has_value());
    const dse::AutomaticStorageTable<64> table{build_tuples, *estimate};
    EXPECT_EQ(table.get_storage(), expected_storage);
    const std::size_t match_count = table.visit_table([](const auto& chosen_table) {
      std::size_t count = 0;
      // The second half of the keys has no match.
      for (const std::size_t key : std::views::iota(std::size_t{0}, 2 * kTupleCount)) {
        count += chosen_table.count_matches(JoinKey{key});
      }
      return count;
    });
    EXPECT_EQ(match_count, kTupleCount);
  }
}

}  // namespace
