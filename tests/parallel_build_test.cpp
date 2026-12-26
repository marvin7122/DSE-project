#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST, TEST_P

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <numeric>  // std::accumulate
#include <random>   // std::mt19937_64
#include <ranges>   // std::views::iota
#include <vector>   // std::vector

#include "chained_hash_table.h"      // dse::ChainedHashTable
#include "join_tuple.h"              // dse::BuildTuple, dse::JoinKey, dse::Payload
#include "key_hash.h"                // dse::compute_key_hash
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::PartitionedBuildSide
#include "unchained_hash_table.h"    // dse::UnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam

namespace {

using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinKey;
using dse::PartitionCount;
using dse::PartitionedBuildSide;
using dse::Payload;
using dse::UnchainedHashTable;
using dse::WorkerTeam;
using ::testing::Each;
using ::testing::UnorderedElementsAreArray;

// Represents the size of a generated build side.
struct TupleSetSize {
  std::size_t tuple_count{};           // The number of tuples.
  std::uint64_t distinct_key_count{};  // All keys lie below this number; at least 1.
};

//______________________________________________________________________________________
// Return random tuples whose keys lie below `distinct_key_count`; the payload is the row number.
std::vector<BuildTuple> generate_tuples(TupleSetSize size) {
  std::vector<BuildTuple> build_tuples(size.tuple_count);
  std::mt19937_64 random_generator{5};  // Fixed seed, so that a failure can be reproduced.
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, size.tuple_count)) {
    build_tuples[row_number] =
        BuildTuple{.key = JoinKey{random_generator() % size.distinct_key_count}, .payload = Payload{row_number}};
  }
  return build_tuples;
}

//______________________________________________________________________________________
// Count how often each row number occurs among all tuples of `build_side`, and expect every tuple in the partition that
// its hash selects.
std::vector<std::size_t> count_visits_per_row(const PartitionedBuildSide& build_side) {
  std::vector<std::size_t> visits_per_row(build_side.count_tuples());
  const PartitionCount partition_count = build_side.get_partition_count();
  for (const std::size_t partition_index : std::views::iota(std::size_t{0}, partition_count.get_count())) {
    build_side.for_each_tuple(partition_index, [&](const BuildTuple& tuple) {
      ++visits_per_row.at(tuple.payload.bits);
      EXPECT_EQ(partition_count.get_partition_index(dse::compute_key_hash(tuple.key)), partition_index);
    });
  }
  return visits_per_row;
}

// Represents one shape of a parallel build.
struct BuildShape {
  std::size_t tuple_count{};      // The size of the build side.
  std::size_t partition_count{};  // The requested partition count.
  std::size_t worker_count{};     // The size of the team.
};

// Represents the test fixture that runs a test once per build shape.
class ParallelBuild : public ::testing::TestWithParam<BuildShape> {};

//______________________________________________________________________________________
// Intent: partitioning keeps every tuple, puts it into the partition of its hash, and counts correctly.
TEST_P(ParallelBuild, collectsEveryTupleIntoItsPartition) {
  const auto [tuple_count, requested_partition_count, worker_count] = GetParam();
  const std::vector<BuildTuple> build_tuples =
      generate_tuples({.tuple_count = tuple_count, .distinct_key_count = 1000});
  WorkerTeam team{worker_count};
  const PartitionedBuildSide build_side{build_tuples, PartitionCount::round_up(requested_partition_count), team};

  EXPECT_EQ(build_side.count_tuples(), tuple_count);
  EXPECT_THAT(count_visits_per_row(build_side), Each(1));
}

//______________________________________________________________________________________
// Intent: a table of 16-byte tuples that are partitioned from blocks finds the same matches as a table over one array.
TEST_P(ParallelBuild, findsTheSameMatchesFromBlocksOfSmallTuples) {
  using SmallBuildTuple = dse::SizedBuildTuple<16>;
  constexpr std::uint64_t kDistinctKeyCount = 1000;
  const auto [tuple_count, requested_partition_count, worker_count] = GetParam();
  const std::vector<BuildTuple> build_tuples =
      generate_tuples({.tuple_count = tuple_count, .distinct_key_count = kDistinctKeyCount});
  // The blocks are empty, partly filled and full.
  std::vector<std::vector<SmallBuildTuple>> tuple_blocks(3 + (tuple_count / 1000));
  for (const BuildTuple& build_tuple : build_tuples) {
    const std::size_t block_index = 1 + (build_tuple.payload.bits / 1000);
    tuple_blocks.at(block_index).push_back(SmallBuildTuple{.key = build_tuple.key, .payload = build_tuple.payload});
  }
  WorkerTeam team{worker_count};
  const std::vector<std::span<const SmallBuildTuple>> tuple_ranges(tuple_blocks.begin(), tuple_blocks.end());
  const dse::BasicPartitionedBuildSide<SmallBuildTuple> build_side{
      tuple_ranges, PartitionCount::round_up(requested_partition_count), team};
  const dse::BasicUnchainedHashTable<SmallBuildTuple> small_table{build_side, team};
  const UnchainedHashTable sequential_table{build_tuples};

  EXPECT_EQ(build_side.count_tuples(), tuple_count);
  for (const std::size_t key : std::views::iota(std::size_t{0}, 2 * kDistinctKeyCount)) {
    EXPECT_THAT(small_table.lookup(JoinKey{key}), UnorderedElementsAreArray(sequential_table.lookup(JoinKey{key})))
        << "key " << key;
  }
}

//______________________________________________________________________________________
// Intent: the parallel builds of both tables return the same matches as the single-threaded build, for present and
// absent keys.
TEST_P(ParallelBuild, findsTheSameMatchesAsTheSequentialBuild) {
  constexpr std::uint64_t kDistinctKeyCount = 1000;
  const auto [tuple_count, requested_partition_count, worker_count] = GetParam();
  const std::vector<BuildTuple> build_tuples =
      generate_tuples({.tuple_count = tuple_count, .distinct_key_count = kDistinctKeyCount});
  WorkerTeam team{worker_count};
  const PartitionedBuildSide build_side{build_tuples, PartitionCount::round_up(requested_partition_count), team};
  const UnchainedHashTable parallel_table{build_side, team};
  const ChainedHashTable parallel_chained_table{build_tuples, team};
  const UnchainedHashTable sequential_table{build_tuples};

  // Twice the key range, so that half of the lookups miss.
  for (const std::size_t key : std::views::iota(std::size_t{0}, 2 * kDistinctKeyCount)) {
    EXPECT_THAT(parallel_table.lookup(JoinKey{key}), UnorderedElementsAreArray(sequential_table.lookup(JoinKey{key})))
        << "key " << key;
    EXPECT_THAT(parallel_chained_table.lookup(JoinKey{key}),
                UnorderedElementsAreArray(sequential_table.lookup(JoinKey{key})))
        << "key " << key;
  }
}

// The shapes cover: no tuples; fewer tuples, and fewer slots, than partitions; one partition; more workers than
// partitions; partitions of several small chunks; and more than one large chunk (65'536 tuples) for one worker.
INSTANTIATE_TEST_SUITE_P(shapes, ParallelBuild,
                         ::testing::Values(BuildShape{0, 16, 4}, BuildShape{3, 64, 4}, BuildShape{10'000, 1, 1},
                                           BuildShape{10'000, 2, 4}, BuildShape{50'000, 64, 4},
                                           BuildShape{150'000, 16, 1}));

//______________________________________________________________________________________
// Intent: no tuple is lost or duplicated when the collection switches to streaming stores, which happens once a worker
// has collected 32 MiB alone, or 4 MiB as one of eight workers. The build side has 48 MB.
TEST(ParallelBuildStreaming, keepsEveryTupleOfALargeBuildSide) {
  constexpr std::size_t kTupleCount = 1'500'000;
  const std::vector<BuildTuple> build_tuples =
      generate_tuples({.tuple_count = kTupleCount, .distinct_key_count = kTupleCount});
  for (const std::size_t worker_count : {std::size_t{1}, std::size_t{8}}) {
    WorkerTeam team{worker_count};
    const PartitionedBuildSide build_side{build_tuples, PartitionCount::round_up(64), team};
    ASSERT_EQ(build_side.count_tuples(), kTupleCount) << worker_count << " workers";
    EXPECT_THAT(count_visits_per_row(build_side), Each(1)) << worker_count << " workers";
  }
}

//______________________________________________________________________________________
// Intent: with a single key (maximal skew), one partition holds all tuples and the others are empty.
TEST(ParallelBuildSkew, keepsAllDuplicatesOfOneKey) {
  constexpr std::size_t kTupleCount = 20'000;
  const std::vector<BuildTuple> build_tuples = generate_tuples({.tuple_count = kTupleCount, .distinct_key_count = 1});
  WorkerTeam team{4};
  const PartitionedBuildSide build_side{build_tuples, PartitionCount::round_up(32), team};
  const UnchainedHashTable table{build_side, team};
  EXPECT_EQ(table.count_matches(JoinKey{0}), kTupleCount);
  // All workers link into the same bucket here, the case with the most contention.
  EXPECT_EQ((ChainedHashTable{build_tuples, team}.count_matches(JoinKey{0})), kTupleCount);
  EXPECT_EQ(table.count_matches(JoinKey{1}), 0);
}

}  // namespace
