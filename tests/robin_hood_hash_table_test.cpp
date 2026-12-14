#include "robin_hood_hash_table.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <map>      // std::map
#include <random>   // std::mt19937_64
#include <ranges>   // std::views::iota
#include <vector>   // std::vector

namespace {

using dse::BuildTuple;
using dse::JoinKey;
using dse::Payload;
using dse::RobinHoodHashTable;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAreArray;

// Represents the size of a random build side.
struct BuildSideSize {
  std::size_t tuple_count;         // The number of build tuples.
  std::size_t distinct_key_count;  // The keys are random numbers below this bound; at least 1.
};

//______________________________________________________________________________________
// Build a table from a random build side, and expect for every key below twice the key bound the same payloads as in a
// `std::map`.
void expect_same_matches_as_map(BuildSideSize size) {
  std::mt19937_64 random_generator{size.tuple_count};  // Fixed seed, so that a failure can be reproduced.
  std::vector<BuildTuple> build_tuples{};
  std::map<std::uint64_t, std::vector<Payload>> expected_payloads{};
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, size.tuple_count)) {
    const std::uint64_t key = random_generator() % size.distinct_key_count;
    build_tuples.push_back(BuildTuple{.key = JoinKey{key}, .payload = Payload{row_number}});
    expected_payloads[key].push_back(Payload{row_number});
  }
  const RobinHoodHashTable table{build_tuples};
  for (const std::size_t key : std::views::iota(std::size_t{0}, 2 * size.distinct_key_count)) {
    ASSERT_THAT(table.lookup(JoinKey{key}), UnorderedElementsAreArray(expected_payloads[key])) << "key " << key;
    ASSERT_EQ(table.count_matches(JoinKey{key}), expected_payloads[key].size()) << "key " << key;
  }
}

//______________________________________________________________________________________
// Intent: a lookup in an empty table ends and finds no payload.
TEST(RobinHoodHashTable, emptyTableHasNoMatches) {
  const RobinHoodHashTable table{std::vector<BuildTuple>{}};
  EXPECT_THAT(table.lookup(JoinKey{42}), IsEmpty());
}

//______________________________________________________________________________________
// Intent: for random keys with duplicates, the table returns the same payloads as a standard map.
TEST(RobinHoodHashTable, matchesStandardMap) {
  expect_same_matches_as_map({.tuple_count = 10'000, .distinct_key_count = 2'000});
}

//______________________________________________________________________________________
// Intent: small tables of every size work, in which displaced tuples often wrap from the last slot to the first.
TEST(RobinHoodHashTable, matchesStandardMapForEverySmallSize) {
  for (const std::size_t tuple_count : std::views::iota(std::size_t{1}, std::size_t{200})) {
    ASSERT_NO_FATAL_FAILURE(expect_same_matches_as_map({.tuple_count = tuple_count, .distinct_key_count = tuple_count}))
        << tuple_count << " tuples";
  }
}

//______________________________________________________________________________________
// Intent: one key with many duplicates displaces its neighbors, and all keys are still found.
TEST(RobinHoodHashTable, findsAllTuplesNextToHeavyDuplicates) {
  expect_same_matches_as_map({.tuple_count = 3'000, .distinct_key_count = 3});
}

}  // namespace
