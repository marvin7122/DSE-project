#ifndef DSE_PARTITIONED_BUILD_SIDE_H
#define DSE_PARTITIONED_BUILD_SIDE_H

#include <cassert>     // assert
#include <cstddef>     // std::size_t
#include <functional>  // std::ref, std::reference_wrapper
#include <optional>    // std::optional
#include <span>        // std::span
#include <vector>      // std::vector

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
  static constexpr std::size_t kTuplesPerSmallChunk = 127;       // Leaves room for the link in 4 KiB.
  static constexpr std::size_t kSmallChunksPerLargeChunk = 512;  // 2 MiB, one huge page.

  // Represents the unit of memory that one partition receives: tuples, and the link to the next chunk of the partition.
  //
  // Optimization E006: the chunks of a partition form a linked list inside the chunks, so that a partition grows
  // without a call to the global allocator, whose lock the workers would otherwise compete for.
  // Source: Birler et al., Section 3.3.1 ("The bump allocators store their memory chunks in a linked list").
  // Evidence: research/experiments/006-linked-chunks/ab.csv.
  struct alignas(64) SmallChunk {
    std::array<BuildTuple, kTuplesPerSmallChunk> tuples;  // Filled from the front.
    // The next chunk of the same partition. The last chunk of a partition has no next chunk, and its link is not
    // initialized; `Partition::tuple_count_before_last_chunk` tells where the list ends.
    std::reference_wrapper<SmallChunk> next_chunk;
  };
  static_assert(sizeof(SmallChunk) == 4096, "A small chunk must fill exactly one 4 KiB page.");

  // Represents the non-empty chunk list of one partition. All chunks except for the last one are full.
  struct ChunkList {
    std::reference_wrapper<SmallChunk> first_chunk;  // Where an iteration starts.
    std::reference_wrapper<SmallChunk> last_chunk;   // Where the next tuple goes.
    std::size_t tuple_count_before_last_chunk{0};    // The number of tuples in all full chunks before the last one.
  };

  // Represents the tuples of one partition.
  struct Partition {
    std::span<BuildTuple> free_tuples{};    // The part of the last chunk that is not written yet.
    std::optional<ChunkList> chunk_list{};  // Absent as long as the partition has no tuple.
  };

  PartitionCount partition_count_;                              // Selects the partition of a tuple.
  std::vector<UninitializedArray<SmallChunk>> large_chunks_{};  // Own the memory of all small chunks.
  std::span<SmallChunk> free_small_chunks_{};                   // The part of the last large chunk not handed out yet.
  std::vector<Partition> partitions_;                           // Indexed by the partition index.

  //______________________________________________________________________________________
  // Return the next unused small chunk; allocate a large chunk if the last one is used up.
  [[nodiscard]] SmallChunk& take_small_chunk();

  //______________________________________________________________________________________
  // Append an unused small chunk to the chunk list of `partition`.
  // Requires: the last chunk of `partition` is full, or `partition` has no chunk.
  void add_small_chunk(Partition& partition);

  //______________________________________________________________________________________
  // Write `tuple` behind the last tuple of its partition.
  void append(const BuildTuple& tuple) {
    Partition& partition = partitions_[partition_count_.get_partition_index(compute_key_hash(tuple.key))];
    if (partition.free_tuples.empty()) {
      add_small_chunk(partition);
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
    if (!partition.chunk_list.has_value()) {
      return 0;
    }
    return partition.chunk_list->tuple_count_before_last_chunk + kTuplesPerSmallChunk - partition.free_tuples.size();
  }

  //______________________________________________________________________________________
  // Call `visit_tuple` with every collected tuple of partition `partition_index`, in the order of collection.
  // Requires: `partition_index` is below the partition count.
  template <typename VisitTuple>
  void for_each_tuple(std::size_t partition_index, VisitTuple visit_tuple) const {
    const Partition& partition = view_partition(partition_index);
    if (!partition.chunk_list.has_value()) {
      return;
    }
    std::reference_wrapper<const SmallChunk> chunk = partition.chunk_list->first_chunk;
    std::size_t remaining_tuple_count = get_tuple_count(partition_index);
    // Only the last chunk may be partly filled, and only its link must not be read.
    while (remaining_tuple_count > kTuplesPerSmallChunk) {
      std::ranges::for_each(chunk.get().tuples, std::ref(visit_tuple));
      remaining_tuple_count -= kTuplesPerSmallChunk;
      chunk = chunk.get().next_chunk;
    }
    assert(&chunk.get() == &partition.chunk_list->last_chunk.get() &&
           "The chunk list of a partition holds more or fewer full chunks than its tuple count says.");
    std::ranges::for_each(std::span{chunk.get().tuples}.first(remaining_tuple_count), std::ref(visit_tuple));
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
