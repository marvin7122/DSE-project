#include "unchained_hash_table.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <cstddef>        // std::size_t
#include <cstdint>        // std::uint64_t
#include <random>         // std::mt19937_64
#include <ranges>         // std::views::iota, std::ranges::subrange
#include <type_traits>    // std::is_copy_constructible_v, std::is_copy_assignable_v
#include <unordered_map>  // std::unordered_multimap
#include <utility>        // std::move
#include <vector>         // std::vector

namespace {

using dse::BuildTuple;
using dse::JoinKey;
using dse::Payload;
using dse::UnchainedHashTable;
using ::testing::Each;
using ::testing::IsEmpty;
using ::testing::Lt;
using ::testing::UnorderedElementsAreArray;

//______________________________________________________________________________________
// Return the payloads that `expected_tuples` stores under `key`, so that a test can compare a lookup against them.
std::vector<Payload> get_expected_payloads(const std::unordered_multimap<std::uint64_t, std::uint64_t>& expected_tuples,
                                           std::uint64_t key) {
  std::vector<Payload> expected_payloads{};
  const auto [first_match, past_last_match] = expected_tuples.equal_range(key);
  for (const auto& [matching_key, payload] : std::ranges::subrange(first_match, past_last_match)) {
    expected_payloads.push_back(Payload{payload});
  }
  return expected_payloads;
}

//______________________________________________________________________________________
// Intent: a table built from no tuples has 2 slots and finds no payload.
TEST(UnchainedHashTable, emptyBuildHasNoMatches) {
  const UnchainedHashTable table{std::vector<BuildTuple>{}};
  EXPECT_EQ(table.get_slot_count(), 2);
  EXPECT_THAT(table.lookup(JoinKey{42}), IsEmpty());
  EXPECT_FALSE(table.could_contain(JoinKey{42}));
}

//______________________________________________________________________________________
// Intent: the directory has `2^ceil(log2(1.125 n))` slots, the size the paper uses for a load factor near 0.65.
TEST(UnchainedHashTable, slotCountFollowsPaper) {
  // 1.125 * 1000 = 1125, so the next power of two is 2048.
  const UnchainedHashTable table{std::vector<BuildTuple>(1000)};
  EXPECT_EQ(table.get_slot_count(), 2048);
}

//______________________________________________________________________________________
// Intent: for random keys with duplicates, the table returns the same payloads as `std::unordered_multimap`, for
// present and absent keys alike.
TEST(UnchainedHashTable, matchesStandardMultimap) {
  constexpr std::uint64_t kTupleCount = 10'000;
  // Keys come from a range smaller than the tuple count, so that duplicates and multi-tuple slots occur.
  constexpr std::uint64_t kDistinctKeyCount = 2'000;

  std::vector<BuildTuple> build_tuples{};
  std::unordered_multimap<std::uint64_t, std::uint64_t> expected_tuples{};
  std::mt19937_64 random_generator{1};  // Fixed seed, so that a failure can be reproduced.
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, kTupleCount)) {
    const std::uint64_t key = random_generator() % kDistinctKeyCount;
    build_tuples.push_back(BuildTuple{.key = JoinKey{key}, .payload = Payload{row_number}});
    expected_tuples.emplace(key, row_number);
  }
  const UnchainedHashTable table{build_tuples};

  // Twice the key range, so that half of the lookups miss.
  for (const std::size_t key : std::views::iota(std::size_t{0}, 2 * kDistinctKeyCount)) {
    const std::vector<Payload> expected_payloads = get_expected_payloads(expected_tuples, key);
    EXPECT_THAT(table.lookup(JoinKey{key}), UnorderedElementsAreArray(expected_payloads)) << "key " << key;
    EXPECT_EQ(table.count_matches(JoinKey{key}), expected_payloads.size()) << "key " << key;
    EXPECT_EQ(table.count_matches_without_filter(JoinKey{key}), expected_payloads.size()) << "key " << key;
  }
}

//______________________________________________________________________________________
// Intent: when every tuple has the same key (maximal skew), one slot holds all tuples and a lookup returns all.
TEST(UnchainedHashTable, keepsAllDuplicatesOfOneKey) {
  constexpr std::uint64_t kTupleCount = 4096;
  std::vector<BuildTuple> build_tuples{};
  std::vector<Payload> expected_payloads{};
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, kTupleCount)) {
    build_tuples.push_back(BuildTuple{.key = JoinKey{7}, .payload = Payload{row_number}});
    expected_payloads.push_back(Payload{row_number});
  }
  const UnchainedHashTable table{build_tuples};

  EXPECT_THAT(table.lookup(JoinKey{7}), UnorderedElementsAreArray(expected_payloads));
  EXPECT_THAT(table.lookup(JoinKey{8}), IsEmpty());
}

//______________________________________________________________________________________
// Intent: the table copies whole 32-byte tuples, so a match returns the payload of the tuple with that key.
TEST(UnchainedHashTable, storesWholeBuildTuples) {
  const std::vector<BuildTuple> build_tuples{
      BuildTuple{.key = JoinKey{1}, .payload = Payload{10}, .carried_columns = {11, 12}},
      BuildTuple{.key = JoinKey{2}, .payload = Payload{20}, .carried_columns = {21, 22}}};
  const UnchainedHashTable table{build_tuples};
  EXPECT_THAT(table.lookup(JoinKey{2}), UnorderedElementsAreArray({Payload{20}}));
}

//______________________________________________________________________________________
// Intent: the Bloom filter never rejects a key that was inserted (no false negatives).
TEST(UnchainedHashTable, filterPassesEveryInsertedKey) {
  constexpr std::size_t kTupleCount = 100'000;
  std::vector<BuildTuple> build_tuples(kTupleCount);
  std::mt19937_64 random_generator{2};
  for (BuildTuple& build_tuple : build_tuples) {
    build_tuple.key = JoinKey{random_generator()};
  }
  const UnchainedHashTable table{build_tuples};

  for (const BuildTuple& build_tuple : build_tuples) {
    ASSERT_TRUE(table.could_contain(build_tuple.key)) << "key " << build_tuple.key.bits;
  }
}

//______________________________________________________________________________________
// Intent: for random keys, the Bloom filter lets fewer than 1 % of absent keys pass. The paper reports 1/168
// (0.6 %) at load factor 0.65; this test only guards against a broken filter, the benchmark measures the rate.
TEST(UnchainedHashTable, filterRejectsMostAbsentKeys) {
  constexpr std::size_t kTupleCount = 100'000;
  constexpr std::size_t kProbeCount = 1'000'000;
  std::vector<BuildTuple> build_tuples(kTupleCount);
  std::mt19937_64 random_generator{3};
  for (BuildTuple& build_tuple : build_tuples) {
    build_tuple.key = JoinKey{random_generator()};
  }
  const UnchainedHashTable table{build_tuples};

  // Fresh random 64-bit keys are absent with probability `1 - 10^5 / 2^64`, i.e. always in practice.
  std::size_t false_positive_count = 0;
  for ([[maybe_unused]] const std::size_t probe_index : std::views::iota(std::size_t{0}, kProbeCount)) {
    if (table.could_contain(JoinKey{random_generator()})) {
      ++false_positive_count;
    }
  }
  EXPECT_THAT(false_positive_count, Lt(kProbeCount / 100));
}

//______________________________________________________________________________________
// Intent: the directory points into the tuple array, so a move must keep every address valid, and a copy, which would
// point into the array of the original, must not compile.
TEST(UnchainedHashTable, keepsTuplesReachableAfterMove) {
  static_assert(!std::is_copy_constructible_v<UnchainedHashTable> && !std::is_copy_assignable_v<UnchainedHashTable>);
  const std::vector<BuildTuple> build_tuples{BuildTuple{.key = JoinKey{1}, .payload = Payload{10}},
                                             BuildTuple{.key = JoinKey{2}, .payload = Payload{20}}};
  UnchainedHashTable original_table{build_tuples};
  const UnchainedHashTable moved_table{std::move(original_table)};
  EXPECT_THAT(moved_table.lookup(JoinKey{1}), UnorderedElementsAreArray({Payload{10}}));
  EXPECT_THAT(moved_table.lookup(JoinKey{2}), UnorderedElementsAreArray({Payload{20}}));
}

}  // namespace
