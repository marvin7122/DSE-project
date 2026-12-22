#include "swiss_hash_table.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <algorithm>  // std::max, std::ranges::all_of, std::ranges::minmax
#include <array>      // std::array
#include <bit>        // std::has_single_bit
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint32_t, std::uint64_t
#include <map>        // std::map
#include <random>     // std::mt19937_64
#include <ranges>     // std::views::iota
#include <utility>    // std::move
#include <vector>     // std::vector

#include "key_hash.h"  // dse::compute_key_hash

namespace {

using dse::BuildTuple;
using dse::compute_key_hash;
using dse::JoinKey;
using dse::Payload;
using dse::SwissHashTable;
using ::testing::ElementsAre;
using ::testing::Ge;
using ::testing::IsEmpty;
using ::testing::Le;
using ::testing::UnorderedElementsAreArray;

// Represents the size of a random build side.
struct BuildSideSize {
  std::size_t tuple_count;         // The number of build tuples.
  std::size_t distinct_key_count;  // The keys are random numbers below this bound; at least 1.
};

//______________________________________________________________________________________
// Return the H2 of `key` as `SwissHashTable` defines it: hash bits 25 to 31.
std::uint32_t get_h2_value(JoinKey key) { return static_cast<std::uint32_t>(compute_key_hash(key).bits) >> 25U; }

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
  const SwissHashTable table{build_tuples};
  for (const std::size_t key : std::views::iota(std::size_t{0}, 2 * size.distinct_key_count)) {
    ASSERT_THAT(table.lookup(JoinKey{key}), UnorderedElementsAreArray(expected_payloads[key])) << "key " << key;
    ASSERT_EQ(table.count_matches(JoinKey{key}), expected_payloads[key].size()) << "key " << key;
  }
}

//______________________________________________________________________________________
// Intent: a lookup in an empty table ends at the first group, which is all empty bytes, and finds no payload.
TEST(SwissHashTable, emptyTableHasNoMatches) {
  const SwissHashTable table{std::vector<BuildTuple>{}};
  EXPECT_THAT(table.lookup(JoinKey{42}), IsEmpty());
  EXPECT_EQ(table.count_matches(JoinKey{42}), 0);
}

//______________________________________________________________________________________
// Intent: a table of one tuple returns that tuple's payload for its key and nothing for another key.
TEST(SwissHashTable, singleTupleIsFound) {
  const SwissHashTable table{std::vector<BuildTuple>{BuildTuple{.key = JoinKey{7}, .payload = Payload{70}}}};
  EXPECT_THAT(table.lookup(JoinKey{7}), ElementsAre(Payload{70}));
  EXPECT_EQ(table.count_matches(JoinKey{7}), 1);
  EXPECT_EQ(table.count_matches(JoinKey{8}), 0);
}

//______________________________________________________________________________________
// Intent: for random keys with duplicates, the table returns the same payloads as a standard map.
TEST(SwissHashTable, matchesStandardMap) {
  expect_same_matches_as_map({.tuple_count = 10'000, .distinct_key_count = 2'000});
}

//______________________________________________________________________________________
// Intent: tables of every size up to 130 tuples work, crossing the group-count steps at 14, 28 and 56 tuples per
// power-of-two group count, where probes wrap from the last group to the first.
TEST(SwissHashTable, matchesStandardMapForEverySmallSize) {
  for (const std::size_t tuple_count : std::views::iota(std::size_t{0}, std::size_t{131})) {
    ASSERT_NO_FATAL_FAILURE(expect_same_matches_as_map(
        {.tuple_count = tuple_count, .distinct_key_count = std::max(tuple_count, std::size_t{1})}))
        << tuple_count << " tuples";
  }
}

//______________________________________________________________________________________
// Intent: 10'000 duplicates of one key fill hundreds of successive groups of the key's triangular sequence, and the
// probe counts every one of them instead of stopping at the first match or at an empty slot.
TEST(SwissHashTable, countsAllDuplicatesOfOneKey) {
  constexpr std::size_t kDuplicateCount = 10'000;
  std::vector<BuildTuple> build_tuples{};
  std::vector<Payload> expected_payloads{};
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, kDuplicateCount)) {
    build_tuples.push_back(BuildTuple{.key = JoinKey{5}, .payload = Payload{row_number}});
    expected_payloads.push_back(Payload{row_number});
  }
  const SwissHashTable table{build_tuples};
  EXPECT_EQ(table.count_matches(JoinKey{5}), kDuplicateCount);
  EXPECT_THAT(table.lookup(JoinKey{5}), UnorderedElementsAreArray(expected_payloads));
  EXPECT_EQ(table.count_matches(JoinKey{6}), 0);
}

//______________________________________________________________________________________
// Intent: one key with many duplicates fills the groups of its sequence, and all other keys are still found.
TEST(SwissHashTable, findsAllTuplesNextToHeavyDuplicates) {
  expect_same_matches_as_map({.tuple_count = 3'000, .distinct_key_count = 3});
}

//______________________________________________________________________________________
// Return the first `wanted_key_count` keys, from 0 upward, that share the H2 and the highest 3 hash bits of key 0, so
// that a test can fill a table with false candidates. Return fewer keys if 5'000'000 keys do not hold enough.
std::vector<std::uint64_t> find_colliding_keys(std::size_t wanted_key_count) {
  const std::uint64_t searched_home_bits = compute_key_hash(JoinKey{0}).bits >> 61U;
  const std::uint32_t searched_h2 = get_h2_value(JoinKey{0});
  std::vector<std::uint64_t> colliding_keys{};  // Keys with the H2 and the home bits of key 0, in search order.
  for (const std::size_t candidate_key : std::views::iota(std::size_t{0}, std::size_t{5'000'000})) {
    if (colliding_keys.size() == wanted_key_count) {
      break;
    }
    const JoinKey candidate{candidate_key};
    if (get_h2_value(candidate) == searched_h2 && compute_key_hash(candidate).bits >> 61U == searched_home_bits) {
      colliding_keys.push_back(candidate_key);
    }
  }
  return colliding_keys;
}

//______________________________________________________________________________________
// Intent: keys that share the H2 and the home group of a probe key are false candidates of the SIMD test; the probe
// rejects every one of them by its full key, so an absent key counts 0 and every stored key counts exactly 1.
//
// The 64 stored tuples size the table to 8 groups of 16 slots, so the home group is the highest 3 hash bits. A brute
// force search over dense keys collects 65 keys with the same 3 home bits and the same H2 as key 0 (expected search
// length about `65 * 8 * 128` keys); the first 64 are stored and the 65th stays absent.
TEST(SwissHashTable, rejectsFalseCandidatesThatShareTheH2) {
  constexpr std::size_t kStoredKeyCount = 64;
  const std::vector<std::uint64_t> colliding_keys = find_colliding_keys(kStoredKeyCount + 1);
  ASSERT_EQ(colliding_keys.size(), kStoredKeyCount + 1);

  std::vector<BuildTuple> build_tuples{};
  for (const std::size_t key_index : std::views::iota(std::size_t{0}, kStoredKeyCount)) {
    build_tuples.push_back(BuildTuple{.key = JoinKey{colliding_keys[key_index]}, .payload = Payload{key_index}});
  }
  const SwissHashTable table{build_tuples};
  ASSERT_EQ(table.get_slot_count(), 128) << "the home bits above assume 8 groups of 16 slots";
  // Every stored key finds its own payload and no payload of the other 63 colliding keys.
  EXPECT_TRUE(std::ranges::all_of(build_tuples, [&table](const BuildTuple& stored_tuple) {
    return table.count_matches(stored_tuple.key) == 1 &&
           table.lookup(stored_tuple.key) == std::vector<Payload>{stored_tuple.payload};
  }));
  EXPECT_EQ(table.count_matches(JoinKey{colliding_keys[kStoredKeyCount]}), 0);
  EXPECT_THAT(table.lookup(JoinKey{colliding_keys[kStoredKeyCount]}), IsEmpty());
}

//______________________________________________________________________________________
// Intent: the slot count is 16 times a power-of-two group count, at most 7/8 of the slots are used, and at least one
// slot stays empty, for build sides on both sides of the sizing steps.
TEST(SwissHashTable, slotCountKeepsTheLoadAndGroupingInvariants) {
  constexpr std::array<std::size_t, 11> kTupleCounts{0, 1, 13, 14, 15, 28, 29, 56, 57, 1'000, 10'000};
  for (const std::size_t tuple_count : kTupleCounts) {
    const SwissHashTable table{std::vector<BuildTuple>(tuple_count)};
    const std::size_t slot_count = table.get_slot_count();
    ASSERT_EQ(slot_count % 16, 0) << tuple_count << " tuples";
    ASSERT_TRUE(std::has_single_bit(slot_count / 16)) << tuple_count << " tuples";
    ASSERT_LE(tuple_count, slot_count / 8 * 7) << tuple_count << " tuples";
    ASSERT_GT(slot_count, tuple_count) << tuple_count << " tuples";
  }
}

//______________________________________________________________________________________
// Intent: a moved table answers lookups exactly as the table it was moved from: no stored value names an address of
// the table's own arrays, only group and slot indices.
TEST(SwissHashTable, movedTableAnswersLookups) {
  SwissHashTable original_table{std::vector<BuildTuple>{BuildTuple{.key = JoinKey{1}, .payload = Payload{10}},
                                                        BuildTuple{.key = JoinKey{2}, .payload = Payload{20}},
                                                        BuildTuple{.key = JoinKey{1}, .payload = Payload{11}}}};
  const SwissHashTable moved_table{std::move(original_table)};
  EXPECT_THAT(moved_table.lookup(JoinKey{1}), UnorderedElementsAreArray({Payload{10}, Payload{11}}));
  EXPECT_THAT(moved_table.lookup(JoinKey{2}), UnorderedElementsAreArray({Payload{20}}));
  EXPECT_EQ(moved_table.count_matches(JoinKey{3}), 0);
}

//______________________________________________________________________________________
// Intent: hash bits 25 to 31, the H2 bits, spread dense keys evenly over all 128 values: every value receives within
// 10 % of the mean count, as `KeyHash.denseKeysSpreadOverHighBits` requires of the highest bits. A skewed H2 would
// make the SIMD test report false candidates far more often than 1 in 128 occupied slots.
TEST(SwissHashTable, h2BitsSpreadDenseKeysEvenly) {
  constexpr std::size_t kH2ValueCount = 128;
  constexpr std::uint64_t kKeyCount = std::uint64_t{1} << 22U;
  std::vector<std::size_t> h2_counts(kH2ValueCount, 0);  // `h2_counts[h]` = keys whose bits 25 to 31 equal `h`.
  for (const std::size_t key : std::views::iota(std::size_t{0}, kKeyCount)) {
    ++h2_counts[get_h2_value(JoinKey{key})];
  }

  constexpr std::size_t kMeanCount = kKeyCount / kH2ValueCount;  // 32768.
  const auto [smallest_count, largest_count] = std::ranges::minmax(h2_counts);
  EXPECT_THAT(smallest_count, Ge(kMeanCount * 9 / 10));
  EXPECT_THAT(largest_count, Le(kMeanCount * 11 / 10));
}

}  // namespace
