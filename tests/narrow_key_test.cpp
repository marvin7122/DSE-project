#include <gmock/gmock.h>  // EXPECT_THAT, UnorderedElementsAre
#include <gtest/gtest.h>  // TEST

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint32_t
#include <limits>   // std::numeric_limits
#include <ranges>   // std::views::iota
#include <vector>   // std::vector

#include "join_tuple.h"              // dse::NarrowBuildTuple, dse::NarrowJoinKey, dse::Payload
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::BasicPartitionedBuildSide
#include "unchained_hash_table.h"    // dse::NarrowUnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam

namespace {

using dse::NarrowBuildTuple;
using dse::NarrowJoinKey;
using dse::NarrowUnchainedHashTable;
using dse::Payload;
using ::testing::UnorderedElementsAre;

constexpr std::uint32_t kKeyCount = 20'000;

//______________________________________________________________________________________
// Return two tuples for each of the dense keys `0` to `kKeyCount - 1`; row `r` has key `r / 2` and payload `r`.
std::vector<NarrowBuildTuple> generate_dense_pairs() {
  std::vector<NarrowBuildTuple> build_tuples{};
  build_tuples.reserve(std::size_t{2} * kKeyCount);
  for (const std::uint32_t row_number : std::views::iota(std::uint32_t{0}, 2 * kKeyCount)) {
    build_tuples.push_back(
        NarrowBuildTuple{.key = NarrowJoinKey{row_number / 2}, .payload = Payload{row_number}, .carried_columns = {}});
  }
  return build_tuples;
}

//______________________________________________________________________________________
// Expect that `table`, built from `generate_dense_pairs()`, finds both tuples of every key and no other key, with
// single probes and with blocks.
void expect_all_pairs(const NarrowUnchainedHashTable& table) {
  std::vector<NarrowJoinKey> probe_keys{};
  for (const std::uint32_t key : std::views::iota(std::uint32_t{0}, 2 * kKeyCount)) {
    probe_keys.push_back(NarrowJoinKey{key});
  }
  const std::vector<std::size_t> batched_counts = table.count_matches_batched(probe_keys);
  for (const std::uint32_t key : std::views::iota(std::uint32_t{0}, 2 * kKeyCount)) {
    const std::size_t expected_count = key < kKeyCount ? 2 : 0;
    ASSERT_EQ(table.count_matches(NarrowJoinKey{key}), expected_count) << "key " << key;
    ASSERT_EQ(batched_counts.at(key), expected_count) << "key " << key;
  }
  EXPECT_THAT(table.lookup(NarrowJoinKey{7}), UnorderedElementsAre(Payload{14}, Payload{15}));
}

//______________________________________________________________________________________
// Intent: a table with 32-bit keys finds every dense key, built with one thread and with four.
TEST(NarrowKey, tableFindsEveryDenseKey) {
  const std::vector<NarrowBuildTuple> build_tuples = generate_dense_pairs();
  expect_all_pairs(NarrowUnchainedHashTable{build_tuples});
  dse::WorkerTeam team{4};
  const dse::BasicPartitionedBuildSide<NarrowBuildTuple> build_side{build_tuples, dse::PartitionCount::round_up(32),
                                                                    team};
  expect_all_pairs(NarrowUnchainedHashTable{build_side, team});
}

//______________________________________________________________________________________
// Intent: the smallest and the largest 32-bit key are ordinary keys.
TEST(NarrowKey, extremeKeysAreLegal) {
  constexpr NarrowJoinKey kLargestKey{std::numeric_limits<std::uint32_t>::max()};
  const std::vector<NarrowBuildTuple> build_tuples{
      NarrowBuildTuple{.key = NarrowJoinKey{0}, .payload = Payload{1}, .carried_columns = {}},
      NarrowBuildTuple{.key = kLargestKey, .payload = Payload{2}, .carried_columns = {}}};
  const NarrowUnchainedHashTable table{build_tuples};
  EXPECT_THAT(table.lookup(NarrowJoinKey{0}), UnorderedElementsAre(Payload{1}));
  EXPECT_THAT(table.lookup(kLargestKey), UnorderedElementsAre(Payload{2}));
  EXPECT_EQ(table.count_matches(NarrowJoinKey{1}), 0);
}

}  // namespace
