#include "partitioned_hash_join.h"  // dse::partitioned_hash_join, dse::partition_probe_tuples, dse::unordered_hash_join

#include <gtest/gtest.h>  // TEST, ASSERT_EQ, EXPECT_EQ, EXPECT_TRUE

#include <algorithm>  // std::ranges::equal, std::ranges::fill, std::ranges::is_sorted, std::ranges::sort
#include <cstddef>    // std::size_t
#include <ranges>     // std::views::chunk, std::views::join, std::views::transform, std::ranges::to
#include <span>       // std::span
#include <tuple>      // std::tuple
#include <vector>     // std::vector

#include "hash_join.h"             // dse::hash_join
#include "join_tuple.h"            // dse::BuildTuple, dse::JoinedTuple, dse::JoinKey, dse::ProbeTuple
#include "key_hash.h"              // dse::compute_key_hash
#include "partition_count.h"       // dse::PartitionCount
#include "unchained_hash_table.h"  // dse::UnchainedHashTable
#include "worker_team.h"           // dse::WorkerTeam
#include "workload.h"              // dse::generate_build_tuples, dse::generate_probe_tuples

namespace {

using dse::BuildTuple;
using dse::JoinedTuple;
using dse::PartitionCount;
using dse::ProbeTuple;

constexpr std::size_t kTupleCount = 6'000;
constexpr std::size_t kMultiplicity = 3;

//______________________________________________________________________________________
// Return 10'000 probe tuples, of which 60 % have a match.
std::vector<ProbeTuple> generate_probe_side() {
  return dse::generate_probe_tuples({.distinct_build_key_count = kTupleCount / kMultiplicity,
                                     .probe_count = 10'000,
                                     .hit_fraction = 0.6,
                                     .seed = 12});
}

//______________________________________________________________________________________
// Return `joined_tuples` sorted by both payloads, so that two joins can be compared regardless of their order.
std::vector<JoinedTuple> sort_joined_tuples(std::vector<JoinedTuple> joined_tuples) {
  std::ranges::sort(joined_tuples, {}, [](const JoinedTuple& joined_tuple) {
    return std::tuple{joined_tuple.probe_payload.bits, joined_tuple.build_payload.bits};
  });
  return joined_tuples;
}

//______________________________________________________________________________________
// Intent: the partitioned join returns the same pairs as the plain join, for one partition, for some, and for more
// partitions than the directory has slots.
TEST(PartitionedHashJoin, matchesPlainJoin) {
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = kTupleCount, .multiplicity = kMultiplicity, .seed = 11});
  const std::vector<ProbeTuple> probe_tuples = generate_probe_side();
  const dse::UnchainedHashTable table{std::span<const BuildTuple>{build_tuples}};
  const std::vector<JoinedTuple> expected_tuples = sort_joined_tuples(dse::hash_join(table, probe_tuples));
  for (const std::size_t partition_count : {std::size_t{1}, std::size_t{64}, std::size_t{65'536}}) {
    EXPECT_EQ(
        sort_joined_tuples(dse::partitioned_hash_join(table, probe_tuples, PartitionCount::round_up(partition_count))),
        expected_tuples)
        << partition_count << " partitions";
  }
  EXPECT_TRUE(dse::partitioned_hash_join(table, {}, PartitionCount::round_up(64)).empty());
}

//______________________________________________________________________________________
// Intent: the partitioning orders the tuples by partition and keeps the order within a partition. The payload is the
// row number, so both together mean that (partition, payload) ascends.
TEST(PartitionedHashJoin, partitioningIsStable) {
  const std::vector<ProbeTuple> probe_tuples = generate_probe_side();
  const PartitionCount partition_count = PartitionCount::round_up(64);
  const auto partitioned_tuples = dse::partition_probe_tuples(probe_tuples, partition_count);
  ASSERT_EQ(partitioned_tuples.get_elements().size(), probe_tuples.size());
  EXPECT_TRUE(std::ranges::is_sorted(partitioned_tuples.get_elements(), {}, [&](const ProbeTuple& probe_tuple) {
    return std::tuple{partition_count.get_partition_index(dse::compute_key_hash(probe_tuple.key)),
                      probe_tuple.payload.bits};
  }));
}

constexpr std::size_t kLargeTupleCount = 500'000;  // Gives a directory of 2^20 slots.

//______________________________________________________________________________________
// Return the build side of a table that is large enough for partitioning, with one tuple per key.
std::vector<BuildTuple> generate_large_build_side() {
  return dse::generate_build_tuples({.tuple_count = kLargeTupleCount, .multiplicity = 1, .seed = 13});
}

//______________________________________________________________________________________
// Return enough probe tuples for partitioning, of which the share `hit_fraction` has a match.
std::vector<ProbeTuple> generate_many_probes(double hit_fraction) {
  return dse::generate_probe_tuples(
      {.distinct_build_key_count = kLargeTupleCount, .probe_count = 600'000, .hit_fraction = hit_fraction, .seed = 14});
}

//______________________________________________________________________________________
// Return `probe_tuples` with the key of the first tuple of every four in all four of them.
std::vector<ProbeTuple> repeat_keys(std::vector<ProbeTuple> probe_tuples) {
  for (const auto group : probe_tuples | std::views::chunk(4)) {
    std::ranges::fill(group | std::views::transform(&ProbeTuple::key), dse::JoinKey{group.front().key});
  }
  return probe_tuples;
}

//______________________________________________________________________________________
// Intent: the join partitions the probe side of a large table if there are many probes with matching, scattered keys,
// and not if one of these conditions is missing.
TEST(PartitionedHashJoin, partitionsOnlyIfEveryConditionHolds) {
  const std::vector<BuildTuple> build_tuples = generate_large_build_side();
  const dse::UnchainedHashTable large_table{std::span<const BuildTuple>{build_tuples}};
  const dse::UnchainedHashTable small_table{std::span<const BuildTuple>{build_tuples}.first(1'000)};
  const std::vector<ProbeTuple> matching_tuples = generate_many_probes(1.0);
  EXPECT_TRUE(dse::should_partition_probe_side(large_table, matching_tuples));
  EXPECT_FALSE(dse::should_partition_probe_side(small_table, matching_tuples));
  EXPECT_FALSE(dse::should_partition_probe_side(large_table, std::span{matching_tuples}.first(1'000)));
  EXPECT_FALSE(dse::should_partition_probe_side(large_table, generate_many_probes(0.0)));
  EXPECT_FALSE(dse::should_partition_probe_side(large_table, repeat_keys(matching_tuples)));
  EXPECT_FALSE(dse::should_partition_probe_side(large_table, {}));
}

//______________________________________________________________________________________
// Intent: the join returns the pairs of the plain join, whether it partitions the probe side or not.
TEST(PartitionedHashJoin, unorderedJoinMatchesPlainJoin) {
  const std::vector<BuildTuple> build_tuples = generate_large_build_side();
  const dse::UnchainedHashTable table{std::span<const BuildTuple>{build_tuples}};
  const std::vector<ProbeTuple> matching_tuples = generate_many_probes(1.0);
  EXPECT_EQ(sort_joined_tuples(dse::unordered_hash_join(table, matching_tuples)),
            sort_joined_tuples(dse::hash_join(table, matching_tuples)));
  const std::vector<ProbeTuple> repeated_tuples = repeat_keys(matching_tuples);
  EXPECT_EQ(sort_joined_tuples(dse::unordered_hash_join(table, repeated_tuples)),
            sort_joined_tuples(dse::hash_join(table, repeated_tuples)));
}

//______________________________________________________________________________________
// Intent: several workers partition exactly like one, also with fewer tuples than workers, and with no tuples.
TEST(PartitionedHashJoin, parallelPartitioningMatchesSequential) {
  const std::vector<ProbeTuple> probe_tuples = generate_probe_side();
  const PartitionCount partition_count = PartitionCount::round_up(64);
  dse::WorkerTeam team{7};
  for (const std::size_t tuple_count : {probe_tuples.size(), std::size_t{3}, std::size_t{0}}) {
    const std::span<const ProbeTuple> some_tuples = std::span{probe_tuples}.first(tuple_count);
    const auto parallel_result = dse::partition_probe_tuples_in_parallel(some_tuples, partition_count, team);
    const auto sequential_result = dse::partition_probe_tuples(some_tuples, partition_count);
    EXPECT_TRUE(std::ranges::equal(parallel_result.get_elements(), sequential_result.get_elements())) << tuple_count;
  }
}

//______________________________________________________________________________________
// Intent: the parallel join returns the pairs of the plain join, split into one part per worker.
TEST(PartitionedHashJoin, parallelJoinMatchesPlainJoin) {
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = kTupleCount, .multiplicity = kMultiplicity, .seed = 11});
  const std::vector<ProbeTuple> probe_tuples = generate_probe_side();
  const dse::UnchainedHashTable table{std::span<const BuildTuple>{build_tuples}};
  dse::WorkerTeam team{4};
  const std::vector<std::vector<JoinedTuple>> joined_parts =
      dse::parallel_partitioned_hash_join(table, probe_tuples, PartitionCount::round_up(64), team);
  EXPECT_EQ(joined_parts.size(), 4);
  EXPECT_EQ(sort_joined_tuples(joined_parts | std::views::join | std::ranges::to<std::vector<JoinedTuple>>()),
            sort_joined_tuples(dse::hash_join(table, probe_tuples)));
}

}  // namespace
