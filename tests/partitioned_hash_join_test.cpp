#include "partitioned_hash_join.h"  // dse::partitioned_hash_join, dse::partition_probe_tuples

#include <gtest/gtest.h>  // TEST, ASSERT_EQ, EXPECT_EQ, EXPECT_TRUE

#include <algorithm>  // std::ranges::is_sorted, std::ranges::sort
#include <cstddef>    // std::size_t
#include <span>       // std::span
#include <tuple>      // std::tuple
#include <vector>     // std::vector

#include "hash_join.h"             // dse::hash_join
#include "join_tuple.h"            // dse::BuildTuple, dse::JoinedTuple, dse::ProbeTuple
#include "key_hash.h"              // dse::compute_key_hash
#include "partition_count.h"       // dse::PartitionCount
#include "unchained_hash_table.h"  // dse::UnchainedHashTable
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

}  // namespace
