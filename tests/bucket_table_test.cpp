#include "bucket_table.h"  // dse::BasicBucketTable, dse::DuplicateKeys

#include <gtest/gtest.h>  // TEST, TYPED_TEST

#include <algorithm>  // std::ranges::transform
#include <array>      // std::array
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint32_t, std::uint64_t
#include <optional>   // std::optional
#include <ranges>     // std::views::iota, std::views::zip
#include <span>       // std::span
#include <vector>     // std::vector

#include "join_tuple.h"              // dse::JoinKey, dse::SizedBuildTuple, dse::collect_values, dse::get_value
#include "key_hash.h"                // dse::KeyHash, dse::compute_key_hash
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::BasicPartitionedBuildSide
#include "worker_team.h"             // dse::WorkerTeam

namespace {

using dse::AdaptiveFilterChoice;
using dse::BasicBucketTable;
using dse::DuplicateKeys;
using dse::JoinKey;
using dse::PartitionCount;
using dse::ProbePath;

constexpr JoinKey kAbsentKey{1};  // The tests use even build keys.

//______________________________________________________________________________________
// Return the build key with number `key_number`; different numbers give different keys that are spread over 64 bits.
JoinKey make_build_key(std::uint64_t key_number) { return JoinKey{key_number * 0x9e37'79b9'7f4a'7c16}; }

//______________________________________________________________________________________
// Return `tuple_count` tuples with the build keys 0, 1, ...; value `v` of the tuple with number `n` is `10 * n + v`.
template <typename Tuple>
std::vector<Tuple> make_tuples(std::size_t tuple_count) {
  std::vector<Tuple> tuples(tuple_count);
  std::uint64_t tuple_number = 0;
  for (Tuple& tuple : tuples) {
    tuple.key = make_build_key(tuple_number);
    for (const std::size_t value_index : std::views::iota(std::size_t{0}, BasicBucketTable<Tuple>::kValueCount)) {
      dse::get_value(tuple, value_index) = (10 * tuple_number) + value_index;
    }
    ++tuple_number;
  }
  return tuples;
}

//______________________________________________________________________________________
// Return the table over `tuples` in `partition_count` partitions, built by `worker_count` workers, or nothing if the
// table refuses them.
template <typename Tuple>
std::optional<BasicBucketTable<Tuple>> try_build(std::span<const Tuple> tuples, PartitionCount partition_count,
                                                 std::size_t worker_count,
                                                 DuplicateKeys duplicate_keys = DuplicateKeys::kRefuse) {
  dse::WorkerTeam team{worker_count};
  const dse::BasicPartitionedBuildSide<Tuple> build_side{tuples, partition_count, team};
  return BasicBucketTable<Tuple>::try_build(build_side, kAbsentKey, duplicate_keys, team);
}

template <typename Tuple>
class BucketTable : public ::testing::Test {};
using TupleTypes = ::testing::Types<dse::SizedBuildTuple<16>, dse::SizedBuildTuple<32>>;
TYPED_TEST_SUITE(BucketTable, TupleTypes);

//______________________________________________________________________________________
// Represents one match: the index of the probe key and the values of the build tuple.
template <typename Tuple>
struct Match {
  std::uint32_t probe_index{};
  BasicBucketTable<Tuple>::Values values{};

  // Compare two matches by both parts.
  friend bool operator==(const Match&, const Match&) = default;
};

//______________________________________________________________________________________
// Return the matches of `probe_keys` in `table`, found on the path that `filter_choice` has chosen.
template <typename Tuple>
std::vector<Match<Tuple>> find_matches_on_path(const BasicBucketTable<Tuple>& table,
                                               const std::vector<JoinKey>& probe_keys,
                                               AdaptiveFilterChoice filter_choice) {
  constexpr std::size_t kValueCount = BasicBucketTable<Tuple>::kValueCount;
  std::vector<std::uint32_t> matched_indices(probe_keys.size());
  std::array<std::vector<std::uint64_t>, kValueCount> matched_values{};
  std::array<std::span<std::uint64_t>, kValueCount> value_spans{};
  for (auto [value_list, value_span] : std::views::zip(matched_values, value_spans)) {
    value_list.resize(probe_keys.size());
    value_span = value_list;
  }
  const std::size_t match_count = table.find_unique_matches(
      probe_keys.size(), [&probe_keys](std::size_t index) { return probe_keys[index]; }, matched_indices, value_spans,
      filter_choice);
  std::vector<Match<Tuple>> matches(match_count);
  for (const std::size_t match_index : std::views::iota(std::size_t{0}, match_count)) {
    matches[match_index].probe_index = matched_indices[match_index];
    std::ranges::transform(matched_values, matches[match_index].values.begin(),
                           [match_index](const auto& value_list) { return value_list[match_index]; });
  }
  return matches;
}

//______________________________________________________________________________________
// Return a choice whose next probe tests the filters.
AdaptiveFilterChoice make_filter_first_choice() {
  AdaptiveFilterChoice filter_choice{};
  filter_choice.record_probe(1, 0);
  EXPECT_EQ(filter_choice.get_next_path(), ProbePath::kFilterFirst);
  return filter_choice;
}

//______________________________________________________________________________________
// Return the matches of `probe_keys` in `table`, and expect the same ones with and without the filters.
template <typename Tuple>
std::vector<Match<Tuple>> find_matches(const BasicBucketTable<Tuple>& table, const std::vector<JoinKey>& probe_keys) {
  std::vector<Match<Tuple>> matches = find_matches_on_path(table, probe_keys, AdaptiveFilterChoice{});
  EXPECT_EQ(find_matches_on_path(table, probe_keys, make_filter_first_choice()), matches);
  return matches;
}

//______________________________________________________________________________________
// Intent: every build key returns all of its values, and absent keys, the marker of free places included, return
// nothing; for tables of one bucket up to many partitions.
TYPED_TEST(BucketTable, findsExactlyTheBuildKeys) {
  for (const std::size_t tuple_count : {std::size_t{0}, std::size_t{1}, std::size_t{7}, std::size_t{100'000}}) {
    const std::vector<TypeParam> tuples = make_tuples<TypeParam>(tuple_count);
    const auto table =
        try_build<TypeParam>(tuples, PartitionCount::round_up(tuple_count / 5'000), tuple_count > 1'000 ? 4 : 1);
    if (!table.has_value()) {
      FAIL() << "Unique keys must not be refused.";
    }

    // The probe keys are the build keys, as many other keys, and the marker of free places.
    std::vector<JoinKey> probe_keys((2 * tuple_count) + 1, kAbsentKey);
    std::ranges::transform(std::views::iota(std::size_t{0}, 2 * tuple_count), probe_keys.begin(), make_build_key);
    std::vector<Match<TypeParam>> expected_matches{};
    expected_matches.reserve(tuple_count);
    for (const TypeParam& tuple : tuples) {
      expected_matches.push_back(
          {.probe_index = static_cast<std::uint32_t>(expected_matches.size()), .values = dse::collect_values(tuple)});
    }
    EXPECT_EQ(find_matches(*table, probe_keys), expected_matches);
  }
}

//______________________________________________________________________________________
// Intent: a key that did not fit into the bucket where its search starts passes the filter of that bucket and is found
// in a later one.
TYPED_TEST(BucketTable, findsOverflowedKeysBehindTheFilters) {
  // Eight keys whose search starts at the first of four buckets, which holds at most four of them.
  std::vector<TypeParam> tuples = make_tuples<TypeParam>(8);
  std::uint64_t key_number = 0;
  for (TypeParam& tuple : tuples) {
    while (dse::compute_key_hash(make_build_key(key_number)).bits >> 62U != 0) {
      ++key_number;
    }
    tuple.key = make_build_key(key_number++);
  }
  const auto table = try_build<TypeParam>(tuples, PartitionCount::round_up(1), 1);
  if (!table.has_value()) {
    FAIL() << "Unique keys must not be refused.";
  }
  std::vector<JoinKey> probe_keys(tuples.size());
  std::ranges::transform(tuples, probe_keys.begin(), [](const TypeParam& tuple) { return tuple.key; });
  EXPECT_EQ(find_matches_on_path(*table, probe_keys, make_filter_first_choice()).size(), tuples.size());
}

//______________________________________________________________________________________
// Intent: an empty build side has no key in any filter, so both paths find nothing.
TYPED_TEST(BucketTable, findsNothingOfAnEmptyBuildSide) {
  const auto table = try_build<TypeParam>(std::span<const TypeParam>{}, PartitionCount::round_up(1), 1);
  if (!table.has_value()) {
    FAIL() << "An empty build side must not be refused.";
  }
  EXPECT_TRUE(find_matches(*table, {make_build_key(0), make_build_key(1), kAbsentKey}).empty());
}

//______________________________________________________________________________________
// Intent: a value next to the keys is not mistaken for a key. The table compares all keys of a bucket at once, and the
// values lie between them.
TYPED_TEST(BucketTable, doesNotFindValues) {
  std::vector<TypeParam> tuples = make_tuples<TypeParam>(1'000);
  // Every value becomes a key that no tuple has. With as few buckets as possible, some probes read the bucket that
  // holds their key as a value.
  std::vector<JoinKey> probe_keys{};
  std::uint64_t key_number = tuples.size();
  for (TypeParam& tuple : tuples) {
    for (const std::size_t value_index : std::views::iota(std::size_t{0}, BasicBucketTable<TypeParam>::kValueCount)) {
      dse::get_value(tuple, value_index) = make_build_key(key_number).bits;
      probe_keys.push_back(make_build_key(key_number));
      ++key_number;
    }
  }
  const auto table = try_build<TypeParam>(tuples, PartitionCount::round_up(1), 1);
  if (!table.has_value()) {
    FAIL() << "Unique keys must not be refused.";
  }
  EXPECT_TRUE(find_matches(*table, probe_keys).empty());
}

//______________________________________________________________________________________
// Intent: a single duplicate in a large build side is noticed, wherever it is.
TYPED_TEST(BucketTable, refusesDuplicates) {
  std::vector<TypeParam> tuples = make_tuples<TypeParam>(50'000);
  tuples.back().key = tuples.front().key;
  EXPECT_FALSE(try_build<TypeParam>(tuples, PartitionCount::round_up(16), 4).has_value());
  EXPECT_FALSE(try_build<TypeParam>(tuples, PartitionCount::round_up(1), 1).has_value());
}

//______________________________________________________________________________________
// Intent: with `kKeepOne`, a key that occurs many times is found once, and the other keys keep their values.
TYPED_TEST(BucketTable, keepsOneOfTheDuplicates) {
  std::vector<TypeParam> tuples = make_tuples<TypeParam>(50'000);
  for (TypeParam& tuple : std::span{tuples}.last(20'000)) {
    tuple.key = tuples.front().key;
  }
  const auto table = try_build<TypeParam>(tuples, PartitionCount::round_up(16), 4, DuplicateKeys::kKeepOne);
  if (!table.has_value()) {
    FAIL() << "The table must accept duplicates.";
  }
  const std::vector<Match<TypeParam>> matches =
      find_matches(*table, {make_build_key(0), make_build_key(1), make_build_key(29'999), make_build_key(30'000)});
  ASSERT_EQ(matches.size(), 3);
  EXPECT_EQ(matches[0].probe_index, 0);
  EXPECT_EQ(matches[1], (Match<TypeParam>{.probe_index = 1, .values = dse::collect_values(tuples[1])}));
  EXPECT_EQ(matches[2], (Match<TypeParam>{.probe_index = 2, .values = dse::collect_values(tuples[29'999])}));
}

//______________________________________________________________________________________
// Intent: different keys with equal hashes would form one long chain, so the table refuses them instead of becoming
// slow. The hash has 32 bits of information, so such keys exist: a CRC is linear, and the keys differ by a multiple of
// its polynomial.
TYPED_TEST(BucketTable, refusesManyEqualHashes) {
  std::vector<TypeParam> tuples{};
  const dse::KeyHash first_hash = dse::compute_key_hash(JoinKey{0});
  // The difference of two keys with equal hashes: any 33-bit pattern of the CRC polynomial, shifted. It is found by
  // trying the bit-reflected polynomial of CRC-32C at every position.
  constexpr std::uint64_t kReflectedPolynomial = (std::uint64_t{0x82F6'3B78} << 1U) | 1U;
  for (const std::uint64_t factor : std::views::iota(std::uint64_t{0}, std::uint64_t{1} << 12U)) {
    // Combine shifted copies of the polynomial according to the bits of `factor`; every combination keeps the hash.
    JoinKey key{0};
    for (const unsigned bit : std::views::iota(0U, 12U)) {
      key.bits ^= ((factor >> bit) & 1U) != 0 ? kReflectedPolynomial << bit : 0;
    }
    if (dse::compute_key_hash(key).bits == first_hash.bits) {
      tuples.push_back(TypeParam{.key = key});
    }
  }
  ASSERT_GT(tuples.size(), 1'000) << "The test needs many different keys with equal hashes.";
  EXPECT_FALSE(try_build<TypeParam>(tuples, PartitionCount::round_up(1), 1).has_value());
}

}  // namespace
