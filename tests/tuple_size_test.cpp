#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TYPED_TEST

#include <cstddef>  // std::size_t
#include <ranges>   // std::views::iota
#include <vector>   // std::vector

#include "chained_hash_table.h"      // dse::BasicChainedHashTable
#include "join_tuple.h"              // dse::SizedBuildTuple, dse::JoinKey, dse::Payload
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::BasicPartitionedBuildSide
#include "unchained_hash_table.h"    // dse::BasicUnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam

namespace {

using dse::JoinKey;
using dse::PartitionCount;
using dse::Payload;
using dse::SizedBuildTuple;
using dse::WorkerTeam;
using ::testing::UnorderedElementsAre;

// Represents the test fixture that runs a test once per tuple size.
template <typename Tuple>
class TupleSize : public ::testing::Test {};

using TupleTypes =
    ::testing::Types<SizedBuildTuple<32>, SizedBuildTuple<64>, SizedBuildTuple<128>, SizedBuildTuple<256>>;
TYPED_TEST_SUITE(TupleSize, TupleTypes);

//______________________________________________________________________________________
// Return `tuple_count` tuples in which row `r` has key `r / 2` and payload `r`, so that every key occurs twice. The
// last carried column repeats the payload, so that a tuple that was copied only in part is noticed.
template <typename Tuple>
std::vector<Tuple> generate_pairs(std::size_t tuple_count) {
  std::vector<Tuple> build_tuples(tuple_count);
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, tuple_count)) {
    Tuple& build_tuple = build_tuples[row_number];
    build_tuple.key = JoinKey{row_number / 2};
    build_tuple.payload = Payload{row_number};
    build_tuple.carried_columns.back() = row_number;
  }
  return build_tuples;
}

//______________________________________________________________________________________
// Expect that `table`, built from `generate_pairs(2 * key_count)`, finds both tuples of every key and no other key.
void expect_all_pairs(const auto& table, std::size_t key_count) {
  for (const std::size_t key : std::views::iota(std::size_t{0}, key_count)) {
    ASSERT_THAT(table.lookup(JoinKey{key}), UnorderedElementsAre(Payload{2 * key}, Payload{(2 * key) + 1}))
        << "key " << key;
  }
  EXPECT_EQ(table.count_matches(JoinKey{key_count}), 0);
}

//______________________________________________________________________________________
// Intent: both tables find both tuples of every key, built with one thread and with four.
TYPED_TEST(TupleSize, bothTablesFindEveryTuple) {
  constexpr std::size_t kKeyCount = 10'000;
  const std::vector<TypeParam> build_tuples = generate_pairs<TypeParam>(2 * kKeyCount);
  WorkerTeam team{4};
  const dse::BasicPartitionedBuildSide<TypeParam> build_side{build_tuples, PartitionCount::round_up(32), team};
  expect_all_pairs(dse::BasicUnchainedHashTable<TypeParam>{build_side, team}, kKeyCount);
  expect_all_pairs(dse::BasicUnchainedHashTable<TypeParam>{build_tuples}, kKeyCount);
  expect_all_pairs(dse::BasicChainedHashTable<TypeParam>{build_tuples, team}, kKeyCount);
  expect_all_pairs(dse::BasicChainedHashTable<TypeParam>{build_tuples}, kKeyCount);
}

//______________________________________________________________________________________
// Intent: the collection keeps every tuple completely, also after it has switched to streaming stores. With four
// workers that happens after 8 MiB per worker; the build side has 64 MB.
TYPED_TEST(TupleSize, collectionKeepsWholeTuples) {
  constexpr std::size_t kTupleCount = 64'000'000 / sizeof(TypeParam);
  const std::vector<TypeParam> build_tuples = generate_pairs<TypeParam>(kTupleCount);
  WorkerTeam team{4};
  constexpr std::size_t kPartitionCount = 16;
  const dse::BasicPartitionedBuildSide<TypeParam> build_side{build_tuples, PartitionCount::round_up(kPartitionCount),
                                                             team};
  ASSERT_EQ(build_side.count_tuples(), kTupleCount);

  std::size_t intact_tuple_count = 0;
  for (const std::size_t partition_index : std::views::iota(std::size_t{0}, kPartitionCount)) {
    build_side.for_each_tuple(partition_index, [&](const TypeParam& tuple) {
      intact_tuple_count += tuple == build_tuples.at(tuple.payload.bits) ? 1U : 0U;
    });
  }
  EXPECT_EQ(intact_tuple_count, kTupleCount);
}

}  // namespace
