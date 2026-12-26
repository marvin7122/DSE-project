#include "join_table.h"

#include <algorithm>  // std::clamp
#include <cassert>    // assert
#include <span>       // std::span
#include <utility>    // std::move

#include "key_types.h"               // dse::NarrowTuple, dse::WideTuple
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::BasicPartitionedBuildSide

namespace dse {

namespace {

//______________________________________________________________________________________
// Return the partition count for the build of `tuple_count` tuples of the type `Tuple` by `team`.
//
// More partitions make each one fit into a smaller cache, but every worker fills its own memory for every partition,
// which takes longer than the build itself if the partitions are small. Evidence: research/experiments/063-*.
template <typename Tuple>
PartitionCount choose_partition_count(std::size_t tuple_count, const WorkerTeam& team) {
  if (team.get_worker_count() == 1) {
    // One worker fills few partitions at a time, so that each can fit into the L2 cache. Evidence: experiments/009-*.
    constexpr std::size_t kLargestPartitionBytes = std::size_t{1} << 17U;
    return PartitionCount::round_up((tuple_count * sizeof(Tuple)) / kLargestPartitionBytes);
  }
  constexpr std::size_t kTuplesPerPartition = 65'536;
  constexpr std::size_t kLeastPartitionCount = 16;
  constexpr std::size_t kLargestPartitionCount = 1024;
  return PartitionCount::round_up(
      std::clamp(tuple_count / kTuplesPerPartition, kLeastPartitionCount, kLargestPartitionCount));
}

}  // namespace

//______________________________________________________________________________________________________________________
template <typename Tuple>
void build_table(std::span<const std::span<const Tuple>> tuple_ranges, std::size_t tuple_count,
                 const std::optional<KeyRange>& key_range, DuplicateKeys duplicate_keys, WorkerTeam& team,
                 JoinTable<Tuple>& table) {
  if (key_range.has_value() && BasicDenseKeyTable<Tuple>::is_suited_for(*key_range, tuple_count)) {
    table.template emplace<BasicDenseKeyTable<Tuple>>(tuple_ranges, tuple_count, *key_range, team);
  } else {
    const PartitionCount partition_count = choose_partition_count<Tuple>(tuple_count, team);
    const BasicPartitionedBuildSide<Tuple> build_side{tuple_ranges, partition_count, team};
    assert(build_side.count_tuples() == tuple_count && "Every build row needs exactly one build tuple.");
    if (const std::optional<JoinKey> absent_key = key_range.and_then(&KeyRange::find_absent_key);
        absent_key.has_value()) {
      if (auto bucket_table = BasicBucketTable<Tuple>::try_build(build_side, *absent_key, duplicate_keys, team);
          bucket_table.has_value()) {
        table.template emplace<BasicBucketTable<Tuple>>(*std::move(bucket_table));
        return;
      }
    }
    table.template emplace<BasicUnchainedHashTable<Tuple>>(build_side, team);
  }
}

// The function is compiled here for the two kinds of build tuples.
template void build_table(std::span<const std::span<const NarrowTuple>>, std::size_t, const std::optional<KeyRange>&,
                          DuplicateKeys, WorkerTeam&, JoinTable<NarrowTuple>&);
template void build_table(std::span<const std::span<const WideTuple>>, std::size_t, const std::optional<KeyRange>&,
                          DuplicateKeys, WorkerTeam&, JoinTable<WideTuple>&);

}  // namespace dse
