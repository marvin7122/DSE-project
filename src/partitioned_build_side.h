#ifndef DSE_PARTITIONED_BUILD_SIDE_H
#define DSE_PARTITIONED_BUILD_SIDE_H

#include <cassert>  // assert
#include <cstddef>  // std::size_t
#include <span>     // std::span
#include <vector>   // std::vector

#include "join_tuple.h"           // dse::BuildTuple
#include "key_hash.h"             // dse::compute_key_hash
#include "partition_count.h"      // dse::PartitionCount
#include "uninitialized_array.h"  // dse::UninitializedArray
#include "worker_team.h"          // dse::WorkerTeam

namespace dse {

// Represents the build tuples that one worker has collected, separated by hash partition.
//
// Idea (Birler et al., Section 3.3.1 and Figure 9): the number of tuples is unknown while they arrive, and one
// allocation per tuple would make the memory allocator the bottleneck. Memory is therefore handed out in three levels:
// the global allocator returns large chunks, a large chunk is cut into small chunks for single partitions, and a small
// chunk is filled tuple by tuple. The tuples of a partition stay mostly contiguous, and because the small chunks of
// many partitions share one large chunk, writing to many partitions touches few memory pages.
//
// Aligned to a cache line, so that the collectors of two workers never share one.
class alignas(64) TupleCollector {
 private:
  static constexpr std::size_t kTuplesPerSmallChunk = 128;  // 4 KiB, the unit that one partition receives.
  static constexpr std::size_t kTuplesPerLargeChunk = std::size_t{1} << 16U;  // 2 MiB, one huge page.
  static_assert(kTuplesPerLargeChunk % kTuplesPerSmallChunk == 0, "Small chunks must fill a large chunk exactly.");

  // Represents the tuples of one partition: a list of small chunks, all full except for the last one.
  struct Partition {
    std::span<BuildTuple> free_tuples{};                // The part of the last small chunk that is not written yet.
    std::vector<std::span<BuildTuple>> small_chunks{};  // All small chunks of the partition, oldest first.
  };

  PartitionCount partition_count_;                              // Selects the partition of a tuple.
  std::vector<UninitializedArray<BuildTuple>> large_chunks_{};  // Own the memory of all small chunks.
  std::span<BuildTuple> free_large_chunk_tuples_{};             // The part of the last large chunk not cut yet.
  std::vector<Partition> partitions_;                           // Indexed by the partition index.

  //______________________________________________________________________________________
  // Return the next unused small chunk; allocate a large chunk if the last one is used up.
  [[nodiscard]] std::span<BuildTuple> take_small_chunk();

  //______________________________________________________________________________________
  // Write `tuple` behind the last tuple of its partition.
  void append(const BuildTuple& tuple) {
    Partition& partition = partitions_[partition_count_.get_partition_index(compute_key_hash(tuple.key))];
    if (partition.free_tuples.empty()) {
      partition.free_tuples = take_small_chunk();
      partition.small_chunks.push_back(partition.free_tuples);
    }
    partition.free_tuples.front() = tuple;
    partition.free_tuples = partition.free_tuples.subspan(1);
  }

  //______________________________________________________________________________________
  // Return the partition with index `partition_index`.
  // Requires: `partition_index` is below the partition count.
  [[nodiscard]] const Partition& view_partition(std::size_t partition_index) const {
    assert(partition_index < partitions_.size() && "view_partition() got an index behind the last partition.");
    return partitions_[partition_index];
  }

 public:
  //______________________________________________________________________________________
  // Construct a collector without tuples that separates its tuples into `partition_count` partitions.
  explicit TupleCollector(PartitionCount partition_count);

  //______________________________________________________________________________________
  // Add a copy of `tuple` (function `consume` in Figure 9).
  void collect(const BuildTuple& tuple) { append(tuple); }

  //______________________________________________________________________________________
  // Return the number of collected tuples of partition `partition_index`.
  // Requires: `partition_index` is below the partition count.
  [[nodiscard]] std::size_t get_tuple_count(std::size_t partition_index) const {
    // Figure 9 counts every tuple; the chunk list already determines the number.
    const Partition& partition = view_partition(partition_index);
    return (partition.small_chunks.size() * kTuplesPerSmallChunk) - partition.free_tuples.size();
  }

  //______________________________________________________________________________________
  // Call `visit_tuple` with every collected tuple of partition `partition_index`, in the order of collection.
  // Requires: `partition_index` is below the partition count.
  template <typename VisitTuple>
  void for_each_tuple(std::size_t partition_index, VisitTuple visit_tuple) const {
    std::size_t remaining_tuple_count = get_tuple_count(partition_index);
    for (const std::span<const BuildTuple> small_chunk : view_partition(partition_index).small_chunks) {
      // Only the last small chunk may be partly filled.
      const std::size_t written_tuple_count = std::min(remaining_tuple_count, small_chunk.size());
      for (const BuildTuple& tuple : small_chunk.first(written_tuple_count)) {
        visit_tuple(tuple);
      }
      remaining_tuple_count -= written_tuple_count;
    }
    assert(remaining_tuple_count == 0 && "The small chunks hold fewer tuples than the partition counted.");
  }
};

// Represents a whole build side: the tuples of all workers, separated by hash partition. It is the input of the
// parallel build of `UnchainedHashTable`.
//
// All collectors use the same partition count, because only this class creates them.
class PartitionedBuildSide {
 private:
  PartitionCount partition_count_;          // The partition count of every collector.
  std::vector<TupleCollector> collectors_;  // One collector per worker, so that collecting needs no synchronization.

  //______________________________________________________________________________________
  // Return the collectors of all workers.
  [[nodiscard]] std::span<const TupleCollector> view_collectors() const { return collectors_; }

  //______________________________________________________________________________________
  // Return the partition count.
  [[nodiscard]] PartitionCount read_partition_count() const { return partition_count_; }

  //______________________________________________________________________________________
  // Let the workers of `team` distribute `build_tuples` over their collectors.
  // Requires: there is one collector per worker of `team`.
  void collect_in_parallel(std::span<const BuildTuple> build_tuples, WorkerTeam& team);

 public:
  //______________________________________________________________________________________
  // Construct the build side from `build_tuples`, which the workers of `team` copy and partition in parallel.
  PartitionedBuildSide(std::span<const BuildTuple> build_tuples, PartitionCount partition_count, WorkerTeam& team);

  //______________________________________________________________________________________
  // Return the partition count.
  [[nodiscard]] PartitionCount get_partition_count() const { return read_partition_count(); }

  //______________________________________________________________________________________
  // Return the number of tuples of all partitions.
  [[nodiscard]] std::size_t count_tuples() const;

  //______________________________________________________________________________________
  // Return the number of tuples of every partition, indexed by the partition index.
  [[nodiscard]] std::vector<std::size_t> count_tuples_per_partition() const;

  //______________________________________________________________________________________
  // Call `visit_tuple` with every tuple of partition `partition_index`, the tuples of all workers one after another.
  // Two calls with the same index visit the tuples in the same order.
  // Requires: `partition_index` is below the partition count.
  template <typename VisitTuple>
  void for_each_tuple(std::size_t partition_index, VisitTuple visit_tuple) const {
    for (const TupleCollector& collector : view_collectors()) {
      collector.for_each_tuple(partition_index, visit_tuple);
    }
  }
};

}  // namespace dse

#endif  // DSE_PARTITIONED_BUILD_SIDE_H
