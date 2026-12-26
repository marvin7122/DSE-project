#include "dense_key_table.h"  // dse::BasicDenseKeyTable, dse::DenseKeyTable, dse::KeyRange

#include <gtest/gtest.h>  // TEST

#include <algorithm>  // std::ranges::generate, std::ranges::sort, std::ranges::transform
#include <cstddef>    // std::size_t
#include <cstdint>    // std::int64_t, std::uint64_t
#include <limits>     // std::numeric_limits
#include <map>        // std::multimap
#include <numeric>    // std::ranges::iota
#include <optional>   // std::nullopt
#include <random>     // std::mt19937_64, std::uniform_int_distribution
#include <ranges>     // std::ranges::subrange, std::views::iota
#include <utility>    // std::pair
#include <vector>     // std::vector

#include "join_tuple.h"   // dse::BuildTuple, dse::JoinKey, dse::Payload, dse::ProbeTuple
#include "worker_team.h"  // dse::WorkerTeam

namespace {

using dse::DenseKeyTable;
using dse::JoinKey;
using dse::KeyRange;
using dse::Payload;
using dse::ProbeTuple;
using Tuple = DenseKeyTable::Tuple;
using PayloadPair = std::pair<std::uint64_t, std::uint64_t>;  // The payloads of a probe tuple and its match.

//______________________________________________________________________________________
// Return the key with the value `value`.
JoinKey make_key(std::int64_t value) { return JoinKey{static_cast<std::uint64_t>(value)}; }

//______________________________________________________________________________________
// Return the range of the keys with the values `values`. Requires: `values` is not empty.
KeyRange make_key_range(const std::vector<std::int64_t>& values) {
  std::vector<JoinKey> keys(values.size());
  std::ranges::transform(values, keys.begin(), make_key);
  return KeyRange{keys};
}

//______________________________________________________________________________________
// Return the blocks as ranges, which the table reads.
std::vector<std::span<const Tuple>> view_ranges(const std::vector<std::vector<Tuple>>& tuple_blocks) {
  return {tuple_blocks.begin(), tuple_blocks.end()};
}

//______________________________________________________________________________________
// Return one tuple per element of `keys` with its position as the payload, split into blocks of 1000 tuples.
std::vector<std::vector<Tuple>> make_tuple_blocks(const std::vector<std::int64_t>& keys) {
  constexpr std::size_t kTuplesPerBlock = 1000;
  std::vector<std::vector<Tuple>> tuple_blocks{};
  for (const std::size_t position : std::views::iota(std::size_t{0}, keys.size())) {
    if (position % kTuplesPerBlock == 0) {
      tuple_blocks.emplace_back();
    }
    tuple_blocks.back().push_back(Tuple{.key = make_key(keys[position]), .payload = Payload{position}});
  }
  return tuple_blocks;
}

//______________________________________________________________________________________
// Return the pairs of positions in `probe_keys` and `build_keys` with equal keys, in ascending order.
std::vector<PayloadPair> join_with_multimap(const std::vector<std::int64_t>& build_keys,
                                            const std::vector<std::int64_t>& probe_keys) {
  std::multimap<std::int64_t, std::uint64_t> reference{};
  for (const std::size_t position : std::views::iota(std::size_t{0}, build_keys.size())) {
    reference.emplace(build_keys[position], position);
  }
  std::vector<PayloadPair> pairs{};
  for (const std::size_t position : std::views::iota(std::size_t{0}, probe_keys.size())) {
    const auto [first_match, end_of_matches] = reference.equal_range(probe_keys[position]);
    for (const auto& [key, build_position] : std::ranges::subrange(first_match, end_of_matches)) {
      pairs.emplace_back(position, build_position);
    }
  }
  std::ranges::sort(pairs);
  return pairs;
}

//______________________________________________________________________________________
// Return the pairs that `table` finds for `probe_keys` with `for_each_match_batched`, in ascending order.
std::vector<PayloadPair> find_pairs(const DenseKeyTable& table, const std::vector<std::int64_t>& probe_keys) {
  std::vector<ProbeTuple> probe_tuples{};
  for (const std::size_t position : std::views::iota(std::size_t{0}, probe_keys.size())) {
    probe_tuples.push_back(ProbeTuple{.key = make_key(probe_keys[position]), .payload = Payload{position}});
  }
  std::vector<PayloadPair> pairs{};
  table.for_each_match_batched(probe_tuples,
                               [&pairs](const ProbeTuple& probe_tuple, const DenseKeyTable::Values& build_values) {
                                 pairs.emplace_back(probe_tuple.payload.bits, build_values.front());
                               });
  std::ranges::sort(pairs);
  return pairs;
}

//______________________________________________________________________________________
// Return the pairs that `table` finds for `probe_keys` with `find_unique_matches`, in the order of the table.
// Requires: the build keys of `table` are unique.
std::vector<PayloadPair> find_unique_pairs(const DenseKeyTable& table, const std::vector<std::int64_t>& probe_keys) {
  std::vector<std::uint32_t> matched_indices(probe_keys.size());
  std::vector<std::uint64_t> matched_payloads(probe_keys.size());
  const std::size_t match_count = table.find_unique_matches(
      probe_keys.size(), [&probe_keys](std::size_t position) { return make_key(probe_keys[position]); },
      matched_indices, {matched_payloads});
  std::vector<PayloadPair> pairs{};
  for (const std::size_t match : std::views::iota(std::size_t{0}, match_count)) {
    pairs.emplace_back(matched_indices[match], matched_payloads[match]);
  }
  return pairs;
}

//______________________________________________________________________________________
// Expect that a table over `build_keys`, built by 1 and by 4 workers, joins `probe_keys` like a `std::multimap`.
void expect_same_join(const std::vector<std::int64_t>& build_keys, const std::vector<std::int64_t>& probe_keys) {
  const std::vector<PayloadPair> expected_pairs = join_with_multimap(build_keys, probe_keys);
  const KeyRange key_range = make_key_range(build_keys);
  const std::vector<std::vector<Tuple>> tuple_blocks = make_tuple_blocks(build_keys);
  for (const std::size_t worker_count : {std::size_t{1}, std::size_t{4}}) {
    dse::WorkerTeam team{worker_count};
    ASSERT_TRUE(DenseKeyTable::is_suited_for(key_range, build_keys.size()));
    const DenseKeyTable table{view_ranges(tuple_blocks), build_keys.size(), key_range, team};
    EXPECT_EQ(find_pairs(table, probe_keys), expected_pairs) << worker_count << " workers";
    if (table.has_unique_keys()) {
      EXPECT_EQ(find_unique_pairs(table, probe_keys), expected_pairs) << worker_count << " workers";
    }
  }
}

//______________________________________________________________________________________
// Represents the numbers from `smallest` to `largest`.
struct NumberRange {
  std::int64_t smallest{};
  std::int64_t largest{};
};

//______________________________________________________________________________________
// Return `count` random keys in `range`.
std::vector<std::int64_t> generate_keys(std::size_t count, NumberRange range) {
  std::mt19937_64 generator{42};  // NOLINT(cert-msc32-c,cert-msc51-cpp): the test needs the same keys in every run.
  std::uniform_int_distribution<std::int64_t> distribution{range.smallest, range.largest};
  std::vector<std::int64_t> keys(count);
  std::ranges::generate(keys, [&] { return distribution(generator); });
  return keys;
}

//______________________________________________________________________________________
// Intent: unique keys with gaps take the path without payload ranges, and the keys in the gaps and beyond both ends of
// the range have no match.
TEST(DenseKeyTable, findsUniqueKeysWithGaps) {
  std::vector<std::int64_t> build_keys{};
  for (const std::int64_t number : std::views::iota(std::int64_t{0}, std::int64_t{20'000})) {
    build_keys.push_back(((number * 7'919 % 20'000) * 3) - 30'000);  // A permutation of every third number.
  }
  expect_same_join(build_keys, generate_keys(50'000, {.smallest = -31'000, .largest = 31'000}));
}

//______________________________________________________________________________________
// Intent: unique keys without gaps take the path without the bitmap, and the keys next to both ends have no match.
TEST(DenseKeyTable, findsUniqueKeysWithoutGaps) {
  std::vector<std::int64_t> build_keys{};
  for (const std::int64_t number : std::views::iota(std::int64_t{0}, std::int64_t{20'000})) {
    build_keys.push_back((number * 7'919 % 20'000) - 10'000);  // A permutation of neighbouring numbers.
  }
  expect_same_join(build_keys, generate_keys(50'000, {.smallest = -10'500, .largest = 10'500}));
}

//______________________________________________________________________________________
// Intent: keys that occur several times, in random order, return all their payloads.
TEST(DenseKeyTable, findsDuplicateKeys) {
  expect_same_join(generate_keys(30'000, {.smallest = 100, .largest = 9'000}),
                   generate_keys(2'000, {.smallest = 0, .largest = 10'000}));
}

//______________________________________________________________________________________
// Intent: runs of one frequent key, which the build counts together, are complete.
TEST(DenseKeyTable, findsOneKeyThatFillsTheBuildSide) {
  expect_same_join(std::vector<std::int64_t>(5'000, 77), {76, 77, 78, 77});
}

//______________________________________________________________________________________
// Intent: a range whose last key is the last bit of a block needs one more block for the keys outside of the range.
TEST(DenseKeyTable, rejectsKeysBehindAFullBlock) {
  std::vector<std::int64_t> build_keys(64);
  std::ranges::iota(build_keys, std::int64_t{0});
  expect_same_join(build_keys, {-1, 0, 31, 32, 63, 64, 65, 127, std::numeric_limits<std::int64_t>::min(),
                                std::numeric_limits<std::int64_t>::max()});
}

//______________________________________________________________________________________
// Intent: ranges at both ends of the number range do not overflow.
TEST(DenseKeyTable, handlesTheSmallestAndTheLargestNumbers) {
  constexpr std::int64_t kSmallest = std::numeric_limits<std::int64_t>::min();
  constexpr std::int64_t kLargest = std::numeric_limits<std::int64_t>::max();
  expect_same_join({kSmallest, kSmallest + 5}, {kSmallest, kSmallest + 1, kSmallest + 5, kLargest, 0});
  expect_same_join({kLargest - 5, kLargest}, {kSmallest, kLargest - 1, kLargest - 5, kLargest, 0});
}

//______________________________________________________________________________________
// Intent: the table refuses key ranges for which its bitmap would be large, among them the largest possible one.
TEST(DenseKeyTable, refusesLargeRanges) {
  KeyRange key_range = make_key_range({0});
  EXPECT_TRUE(DenseKeyTable::is_suited_for(key_range, 1));
  key_range.extend_by(make_key_range({127'999'999}));
  EXPECT_TRUE(DenseKeyTable::is_suited_for(key_range, 1'000'000));
  EXPECT_FALSE(DenseKeyTable::is_suited_for(key_range, 999'999));
  key_range.extend_by(
      make_key_range({std::numeric_limits<std::int64_t>::max(), std::numeric_limits<std::int64_t>::min()}));
  EXPECT_FALSE(DenseKeyTable::is_suited_for(key_range, 1'000'000));
}

//______________________________________________________________________________________
// Intent: a key is present once, no matter how often it occurs, and its rank counts the smaller different keys.
TEST(DenseKeyTable, findsPresentKeysOnce) {
  std::vector<std::vector<Tuple>> blocks(1);
  for (const std::int64_t key : {7, 3, 7, 7, 10}) {
    blocks.front().push_back(Tuple{.key = make_key(key)});
  }
  dse::WorkerTeam team{1};
  const DenseKeyTable table{view_ranges(blocks), 5, make_key_range({3, 10}), team};
  const std::vector<JoinKey> probe_keys{make_key(2), make_key(3), make_key(7), make_key(8), make_key(10), make_key(11)};
  std::vector<std::uint32_t> indices(probe_keys.size());
  std::vector<std::uint64_t> ranks(probe_keys.size());
  ASSERT_EQ(table.find_present_keys(
                probe_keys.size(), [&probe_keys](std::size_t index) { return probe_keys[index]; }, indices, ranks),
            3);
  EXPECT_TRUE(std::ranges::equal(std::span{indices}.first(3), std::array<std::uint32_t, 3>{1, 2, 4}));
  EXPECT_TRUE(std::ranges::equal(std::span{ranks}.first(3), std::array<std::uint64_t, 3>{0, 1, 2}));
}

//______________________________________________________________________________________
// Intent: every range but the largest possible one has an absent key, which is never inside of the range.
TEST(KeyRange, findsAnAbsentKey) {
  constexpr std::int64_t kSmallest = std::numeric_limits<std::int64_t>::min();
  constexpr std::int64_t kLargest = std::numeric_limits<std::int64_t>::max();
  EXPECT_EQ(make_key_range({5, 7}).find_absent_key(), make_key(4));
  EXPECT_EQ(make_key_range({kSmallest, 0}).find_absent_key(), make_key(kLargest));
  EXPECT_EQ(make_key_range({kSmallest, kLargest}).find_absent_key(), std::nullopt);
}

}  // namespace
