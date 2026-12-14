#include "chained_hash_table.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <cstddef>        // std::size_t
#include <cstdint>        // std::uint64_t
#include <random>         // std::mt19937_64
#include <ranges>         // std::views::iota
#include <unordered_map>  // std::unordered_multimap
#include <vector>         // std::vector

namespace {

using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinKey;
using dse::Payload;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAreArray;

//______________________________________________________________________________________
// Intent: a lookup in an empty table finds no payload.
TEST(ChainedHashTable, emptyTableHasNoMatches) {
  const ChainedHashTable table{std::vector<BuildTuple>{}};
  EXPECT_THAT(table.lookup(JoinKey{42}), IsEmpty());
}

//______________________________________________________________________________________
// Intent: for random keys with duplicates, the table returns the same payloads as `std::unordered_multimap`.
TEST(ChainedHashTable, matchesStandardMultimap) {
  constexpr std::uint64_t kTupleCount = 10'000;
  // Keys come from a range smaller than the tuple count, so that duplicates and long chains occur.
  constexpr std::uint64_t kDistinctKeyCount = 2'000;

  std::vector<BuildTuple> build_tuples{};
  std::unordered_multimap<std::uint64_t, std::uint64_t> expected_tuples{};
  std::mt19937_64 random_generator{1};  // Fixed seed, so that a failure can be reproduced.

  for (const std::size_t row_number : std::views::iota(std::size_t{0}, kTupleCount)) {
    const std::uint64_t key = random_generator() % kDistinctKeyCount;
    build_tuples.push_back(BuildTuple{.key = JoinKey{key}, .payload = Payload{row_number}});
    expected_tuples.emplace(key, row_number);
  }
  const ChainedHashTable table{build_tuples};

  // Twice the key range, so that half of the lookups miss.
  for (const std::size_t key : std::views::iota(std::size_t{0}, 2 * kDistinctKeyCount)) {
    std::vector<Payload> expected_payloads{};
    const auto [first_match, past_last_match] = expected_tuples.equal_range(key);
    for (const auto& [matching_key, row_number] : std::ranges::subrange(first_match, past_last_match)) {
      expected_payloads.push_back(Payload{row_number});
    }
    EXPECT_THAT(table.lookup(JoinKey{key}), UnorderedElementsAreArray(expected_payloads)) << "key " << key;
    EXPECT_EQ(table.count_matches(JoinKey{key}), expected_payloads.size()) << "key " << key;
    EXPECT_EQ(table.count_matches_without_filter(JoinKey{key}), expected_payloads.size()) << "key " << key;
  }
}

//______________________________________________________________________________________
// Intent: a whole 32-byte tuple goes in, and its payload comes out under its key.
TEST(ChainedHashTable, storesWholeBuildTuples) {
  const std::vector<BuildTuple> build_tuples{
      BuildTuple{.key = JoinKey{1}, .payload = Payload{10}, .carried_columns = {11, 12}}};
  const ChainedHashTable table{build_tuples};
  EXPECT_THAT(table.lookup(JoinKey{1}), UnorderedElementsAreArray({Payload{10}}));
}

//______________________________________________________________________________________
// Intent: the Bloom filter in the bucket heads never rejects a key that was inserted (no false negatives), and
// rejects keys in empty buckets.
TEST(ChainedHashTable, filterPassesEveryInsertedKey) {
  constexpr std::size_t kTupleCount = 100'000;
  std::vector<BuildTuple> build_tuples(kTupleCount);
  std::mt19937_64 random_generator{2};
  for (BuildTuple& build_tuple : build_tuples) {
    build_tuple.key = JoinKey{random_generator()};
  }
  const ChainedHashTable table{build_tuples};
  for (const BuildTuple& build_tuple : build_tuples) {
    ASSERT_TRUE(table.could_contain(build_tuple.key)) << "key " << build_tuple.key.bits;
  }
  EXPECT_FALSE(ChainedHashTable{std::vector<BuildTuple>{}}.could_contain(JoinKey{42}));
}

}  // namespace
