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
  const ChainedHashTable table{16};
  EXPECT_THAT(table.lookup(JoinKey{42}), IsEmpty());
}

//______________________________________________________________________________________
// Intent: a table keeps every tuple when it receives more tuples than it was sized for.
TEST(ChainedHashTable, keepsAllTuplesBeyondExpectedCount) {
  ChainedHashTable table{0};
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, std::size_t{100})) {
    table.insert(JoinKey{row_number}, Payload{row_number});
  }
  for (const std::size_t key : std::views::iota(std::size_t{0}, std::size_t{100})) {
    EXPECT_THAT(table.lookup(JoinKey{key}), UnorderedElementsAreArray({Payload{key}})) << "key " << key;
  }
}

//______________________________________________________________________________________
// Intent: for random keys with duplicates, the table returns the same payloads as `std::unordered_multimap`.
TEST(ChainedHashTable, matchesStandardMultimap) {
  constexpr std::uint64_t kTupleCount = 10'000;
  // Keys come from a range smaller than the tuple count, so that duplicates and long chains occur.
  constexpr std::uint64_t kDistinctKeyCount = 2'000;

  ChainedHashTable table{kTupleCount};
  std::unordered_multimap<std::uint64_t, std::uint64_t> expected_tuples{};
  std::mt19937_64 random_generator{1};  // Fixed seed, so that a failure can be reproduced.

  for (const std::size_t row_number : std::views::iota(std::size_t{0}, kTupleCount)) {
    const std::uint64_t key = random_generator() % kDistinctKeyCount;
    table.insert(JoinKey{key}, Payload{row_number});
    expected_tuples.emplace(key, row_number);
  }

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
  ChainedHashTable table{4};
  table.insert(BuildTuple{.key = JoinKey{1}, .payload = Payload{10}, .carried_columns = {11, 12}});
  EXPECT_THAT(table.lookup(JoinKey{1}), UnorderedElementsAreArray({Payload{10}}));
}

//______________________________________________________________________________________
// Intent: the Bloom filter in the bucket heads never rejects a key that was inserted (no false negatives), and
// rejects keys in empty buckets.
TEST(ChainedHashTable, filterPassesEveryInsertedKey) {
  constexpr std::size_t kTupleCount = 100'000;
  ChainedHashTable table{kTupleCount};
  std::vector<JoinKey> inserted_keys{};
  std::mt19937_64 random_generator{2};
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, std::size_t{kTupleCount})) {
    const JoinKey key{random_generator()};
    table.insert(key, Payload{row_number});
    inserted_keys.push_back(key);
  }
  for (const JoinKey inserted_key : inserted_keys) {
    ASSERT_TRUE(table.could_contain(inserted_key)) << "key " << inserted_key.bits;
  }
  EXPECT_FALSE(ChainedHashTable{16}.could_contain(JoinKey{42}));
}

}  // namespace
