#ifndef DSE_PARTITIONED_BUILD_SIDE_H
#define DSE_PARTITIONED_BUILD_SIDE_H

#include <array>       // std::array
#include <cassert>     // assert
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint8_t
#include <functional>  // std::ref, std::reference_wrapper
#include <optional>    // std::optional
#include <span>        // std::span
#include <vector>      // std::vector

#include "join_tuple.h"           // dse::BuildTuple
#include "key_hash.h"             // dse::compute_key_hash
#include "partition_count.h"      // dse::PartitionCount
#include "streaming_store.h"      // dse::stream_tuple, dse::finish_streaming_stores
#include "uninitialized_array.h"  // dse::UninitializedArray
#include "worker_team.h"          // dse::WorkerTeam

namespace dse {

// Represents how a tuple collector writes its chunks: the optimized collection of this project.
struct OptimizedCollectionPolicy {
  static constexpr std::size_t kSmallChunkBytes = 16'384;  // The chunk size kept by experiment 022.
  static constexpr bool kUseStreamingStores = true;        // The switch of experiments 021 and 028.
};

// Represents the collection exactly as Birler et al. describe it: the paper relies on its small chunks for the
// write-combine effect (Section 3.3.1) and uses no non-temporal stores. The paper states no chunk size; 4 KiB is
// the page size that its small chunks share, kept as a labelled assumption of this project.
struct PaperCollectionPolicy {
  static constexpr std::size_t kSmallChunkBytes = 4'096;
  static constexpr bool kUseStreamingStores = false;
};

// Represents the build tuples that one worker has collected, separated by hash partition.
//
// Idea (Birler et al., Section 3.3.1 and Figure 9): the number of tuples is unknown while they arrive, and one
// allocation per tuple would make the memory allocator the bottleneck. Memory is therefore handed out in three levels:
// the global allocator returns large chunks, a large chunk is cut into small chunks for single partitions, and a small
// chunk is filled tuple by tuple. The tuples of a partition stay mostly contiguous, and because the small chunks of
// many partitions share one large chunk, writing to many partitions touches few memory pages.
//
// Aligned to a cache line, so that the collectors of two workers never share one.
template <typename Tuple, typename CollectionPolicy = OptimizedCollectionPolicy>
class alignas(64) BasicTupleCollector {
 private:
  // Optimization E022: chunks of 16 KiB instead of 4 KiB, so that a partition needs new memory less often and its
  // tuples lie in longer contiguous pieces for the two passes of the construction. Source: Birler et al., Section 3.3.1
  // (small chunks per partition; the paper does not state their size). Evidence:
  // research/experiments/022-chunks-of-16-kib/ab.csv.
  static constexpr std::size_t kSmallChunkBytes = CollectionPolicy::kSmallChunkBytes;
  static constexpr std::size_t kSmallChunksPerLargeChunk = (std::size_t{2} << 20U) / kSmallChunkBytes;  // 2 MiB.
  // As many tuples as fit next to the link: 511 tuples of 32 bytes, 63 tuples of 256 bytes.
  static constexpr std::size_t kTuplesPerSmallChunk = (kSmallChunkBytes - sizeof(void*)) / sizeof(Tuple);
  // Whether two tuples share a cache line. Larger tuples fill whole cache lines.
  static constexpr bool kTwoTuplesPerCacheLine = sizeof(Tuple) == 32;

  // Represents the unit of memory that one partition receives: tuples, and the link to the next chunk of the partition.
  //
  // Optimization E006: the chunks of a partition form a linked list inside the chunks, so that a partition grows
  // without a call to the global allocator, whose lock the workers would otherwise compete for.
  // Source: Birler et al., Section 3.3.1 ("The bump allocators store their memory chunks in a linked list").
  // Evidence: research/experiments/006-linked-chunks/ab.csv.
  struct alignas(kSmallChunkBytes) SmallChunk {
    std::array<Tuple, kTuplesPerSmallChunk> tuples;  // Filled from the front.
    // The next chunk of the same partition. The last chunk of a partition has no next chunk, and its link is not
    // initialized; `Partition::tuple_count_before_last_chunk` tells where the list ends.
    std::reference_wrapper<SmallChunk> next_chunk;
  };
  static_assert(sizeof(SmallChunk) == kSmallChunkBytes,
                "A small chunk must have no unused bytes behind its last cache line.");

  // Represents the non-empty chunk list of one partition. All chunks except for the last one are full.
  struct ChunkList {
    std::reference_wrapper<SmallChunk> first_chunk;  // Where an iteration starts.
    std::reference_wrapper<SmallChunk> last_chunk;   // Where the next tuple goes.
    std::size_t tuple_count_before_last_chunk{0};    // The number of tuples in all full chunks before the last one.
  };

  // Represents how the tuples of a small chunk are written. It never changes within a chunk.
  //
  // Optimization E021: a build side that exceeds the L3 cache goes to memory anyway. From there on, whole cache lines
  // are written with non-temporal stores, so that the processor does not read the line from memory
  // before it overwrites it. Smaller build sides stay in the cache, where the construction finds them.
  // Source: Balkesen et al., ICDE 2013 (write-combine buffers); Intel Optimization Reference Manual.
  // Evidence: research/experiments/021-streaming-switch/ab.csv.
  enum class WriteMode : std::uint8_t {
    kCached,     // Every tuple is written at once with ordinary stores.
    kStreaming,  // Every cache line is written at once; a tuple of 32 bytes waits for the second one of its line.
  };

  PartitionCount partition_count_;                              // Selects the partition of a tuple.
  std::vector<UninitializedArray<SmallChunk>> large_chunks_{};  // Own the memory of all small chunks.
  std::span<SmallChunk> free_small_chunks_{};                   // The part of the last large chunk not handed out yet.

  // The three arrays below have one element per partition, indexed by the partition index.
  //
  // Optimization E041: every appended tuple needs only the free places and the write mode of its partition, 17 bytes.
  // They lie apart from the chunk list, which changes once per chunk, so that the data of 1'024 partitions fits into
  // the L1 cache. Source: Chilimbi et al., "Cache-Conscious Structure Definition", PLDI 1999 (hot/cold splitting).
  // Evidence: research/experiments/041-collector-hot-metadata/ab.csv.
  std::vector<std::span<Tuple>> free_tuples_;          // The part of the last chunk that is not written yet.
  std::vector<WriteMode> write_modes_;                 // How the last chunk is written.
  std::vector<std::optional<ChunkList>> chunk_lists_;  // Absent as long as the partition has no tuple.
  // `waiting_tuples_[p]` = the first tuple of the half-filled cache line of partition `p`; meaningless unless
  // `has_waiting_tuple(p)`.
  std::vector<Tuple> waiting_tuples_;
  std::size_t cached_large_chunk_count_;  // The number of large chunks that are written with ordinary stores.

  //______________________________________________________________________________________
  // Return how many large chunks one of `worker_count` workers may fill before the tuples of all workers exceed the L3
  // cache.
  // Requires: `worker_count` is at least 1.
  [[nodiscard]] static std::size_t cached_large_chunk_count_for(std::size_t worker_count);

  //______________________________________________________________________________________
  // Return the next unused small chunk; allocate a large chunk if the last one is used up.
  [[nodiscard]] SmallChunk& take_small_chunk();

  //______________________________________________________________________________________
  // Append an unused small chunk to the chunk list of partition `partition_index`.
  // Requires: the last chunk of the partition is full, or the partition has no chunk.
  void add_small_chunk(std::size_t partition_index);

  //______________________________________________________________________________________
  // Return whether the first tuple of a cache line of partition `partition_index` waits for the second one.
  //
  // Chunks start at a cache line and hold an odd number of tuples, so a line is half filled if and only if the number
  // of free tuples is even. A full chunk has no half-filled line. Tuples of 64 bytes or more never wait.
  [[nodiscard]] bool has_waiting_tuple(std::size_t partition_index) const {
    static_assert(kTuplesPerSmallChunk % 2 == 1);
    const std::size_t free_tuple_count = free_tuples_[partition_index].size();
    return kTwoTuplesPerCacheLine && write_modes_[partition_index] == WriteMode::kStreaming && free_tuple_count > 0 &&
           free_tuple_count % 2 == 0;
  }

  //______________________________________________________________________________________
  // Return the place in the last chunk of partition `partition_index` where its waiting tuple belongs.
  // Requires: `has_waiting_tuple(partition_index)`.
  [[nodiscard]] Tuple& get_waiting_place(std::size_t partition_index) const {
    const std::optional<ChunkList>& chunk_list = chunk_lists_[partition_index];
    assert(has_waiting_tuple(partition_index) && chunk_list.has_value() &&
           "get_waiting_place() got a partition without a waiting tuple.");
    return chunk_list->last_chunk.get().tuples[kTuplesPerSmallChunk - free_tuples_[partition_index].size() - 1];
  }

  //______________________________________________________________________________________
  // Put `tuple` into the first free place of the last chunk of partition `partition_index`, or let it wait if it is the
  // first one of its cache line. The free places stay unchanged.
  // Requires: the last chunk has a free place and the write mode `kStreaming`.
  void stream_or_wait(const Tuple& tuple, std::size_t partition_index);

  //______________________________________________________________________________________
  // Write every waiting tuple to its chunk.
  void write_waiting_tuples();

  //______________________________________________________________________________________
  // Add `tuple` behind the last tuple of its partition.
  void append(const Tuple& tuple) {
    const std::size_t partition_index = partition_count_.get_partition_index(compute_key_hash(tuple.key));
    std::span<Tuple>& free_tuples = free_tuples_[partition_index];
    if (free_tuples.empty()) {
      add_small_chunk(partition_index);
    }
    if (write_modes_[partition_index] == WriteMode::kCached) {
      free_tuples.front() = tuple;
    } else {
      stream_or_wait(tuple, partition_index);
    }
    free_tuples = free_tuples.subspan(1);
  }

  //______________________________________________________________________________________
  // Return the chunk list of partition `partition_index`; it is absent if the partition has no tuple.
  // Requires: `partition_index` is below the partition count.
  [[nodiscard]] const std::optional<ChunkList>& view_chunk_list(std::size_t partition_index) const {
    assert(partition_index < chunk_lists_.size() && "view_chunk_list() got an index behind the last partition.");
    return chunk_lists_[partition_index];
  }

  //______________________________________________________________________________________
  // Return the number of tuples that still fit into the last chunk of partition `partition_index`.
  // Requires: `partition_index` is below the partition count.
  [[nodiscard]] std::size_t count_free_tuples(std::size_t partition_index) const {
    assert(partition_index < free_tuples_.size() && "count_free_tuples() got an index behind the last partition.");
    return free_tuples_[partition_index].size();
  }

 public:
  //______________________________________________________________________________________
  // Construct a collector without tuples that separates its tuples into `partition_count` partitions, for one of
  // `worker_count` workers that collect at the same time and share the L3 cache.
  // Requires: `worker_count` is at least 1.
  BasicTupleCollector(PartitionCount partition_count, std::size_t worker_count);

  //______________________________________________________________________________________
  // Add a copy of `tuple` (function `consume` in Figure 9).
  // The tuple can be read only after the next call of `finish_collecting`.
  void collect(const Tuple& tuple) { append(tuple); }

  //______________________________________________________________________________________
  // Make all collected tuples readable, also for other threads that synchronize with this one afterward.
  // Requires: the calling thread is the one that collected the tuples.
  void finish_collecting() { write_waiting_tuples(); }

  //______________________________________________________________________________________
  // Return the number of collected tuples of partition `partition_index`.
  // Requires: `partition_index` is below the partition count.
  [[nodiscard]] std::size_t get_tuple_count(std::size_t partition_index) const {
    // Figure 9 counts every tuple; the chunk list already determines the number.
    const std::optional<ChunkList>& chunk_list = view_chunk_list(partition_index);
    if (!chunk_list.has_value()) {
      return 0;
    }
    return chunk_list->tuple_count_before_last_chunk + kTuplesPerSmallChunk - count_free_tuples(partition_index);
  }

  //______________________________________________________________________________________
  // Call `visit_tuple` with every collected tuple of partition `partition_index`, in the order of collection.
  // Requires: `partition_index` is below the partition count, and `finish_collecting` was called after the last tuple.
  template <typename VisitTuple>
  void for_each_tuple(std::size_t partition_index, VisitTuple visit_tuple) const {
    const std::optional<ChunkList>& chunk_list = view_chunk_list(partition_index);
    if (!chunk_list.has_value()) {
      return;
    }
    std::reference_wrapper<const SmallChunk> chunk = chunk_list->first_chunk;
    std::size_t remaining_tuple_count = get_tuple_count(partition_index);
    // Only the last chunk may be partly filled, and only its link must not be read.
    while (remaining_tuple_count > kTuplesPerSmallChunk) {
      std::ranges::for_each(chunk.get().tuples, std::ref(visit_tuple));
      remaining_tuple_count -= kTuplesPerSmallChunk;
      chunk = chunk.get().next_chunk;
    }
    assert(&chunk.get() == &chunk_list->last_chunk.get() &&
           "The chunk list of a partition holds more or fewer full chunks than its tuple count says.");
    std::ranges::for_each(std::span{chunk.get().tuples}.first(remaining_tuple_count), std::ref(visit_tuple));
  }
};

// Represents a whole build side: the tuples of all workers, separated by hash partition. It is the input of the
// parallel build of `BasicUnchainedHashTable`.
//
// All collectors use the same partition count, because only this class creates them.
template <typename Tuple, typename CollectionPolicy = OptimizedCollectionPolicy>
class BasicPartitionedBuildSide {
 private:
  PartitionCount partition_count_;  // The partition count of every collector.
  std::vector<BasicTupleCollector<Tuple, CollectionPolicy>>
      collectors_;  // One collector per worker, so that collecting needs no synchronization.

  //______________________________________________________________________________________
  // Return one empty collector for each of `worker_count` workers.
  [[nodiscard]] static std::vector<BasicTupleCollector<Tuple, CollectionPolicy>> create_collectors(
      PartitionCount partition_count, std::size_t worker_count);

  //______________________________________________________________________________________
  // Return the collectors of all workers.
  [[nodiscard]] std::span<const BasicTupleCollector<Tuple, CollectionPolicy>> view_collectors() const {
    return collectors_;
  }

  //______________________________________________________________________________________
  // Return the partition count.
  [[nodiscard]] PartitionCount read_partition_count() const { return partition_count_; }

  //______________________________________________________________________________________
  // Let the workers of `team` distribute `build_tuples` over their collectors.
  // Requires: there is one collector per worker of `team`.
  void collect_in_parallel(std::span<const Tuple> build_tuples, WorkerTeam& team);

  //______________________________________________________________________________________
  // Let the workers of `team` distribute the tuples of `tuple_ranges` over their collectors, one block at a time.
  // Requires: there is one collector per worker of `team`.
  void collect_ranges_in_parallel(std::span<const std::span<const Tuple>> tuple_ranges, WorkerTeam& team);

  //______________________________________________________________________________________
  // Let every worker of `team` write the tuples that still wait in its collector.
  // Requires: there is one collector per worker of `team`.
  void finish_collecting(WorkerTeam& team);

 public:
  //______________________________________________________________________________________
  // Construct the build side from `build_tuples`, which the workers of `team` copy and partition in parallel.
  BasicPartitionedBuildSide(std::span<const Tuple> build_tuples, PartitionCount partition_count, WorkerTeam& team);

  //______________________________________________________________________________________
  // Construct the build side from the tuples of all `tuple_ranges`, for example the blocks that the threads of a query
  // have collected. A worker takes one block at a time, so the blocks should be small and of similar size.
  BasicPartitionedBuildSide(std::span<const std::span<const Tuple>> tuple_ranges, PartitionCount partition_count,
                            WorkerTeam& team);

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
    for (const BasicTupleCollector<Tuple, CollectionPolicy>& collector : view_collectors()) {
      collector.for_each_tuple(partition_index, visit_tuple);
    }
  }
};

// The build side with the 32-byte tuples of the paper.
using PartitionedBuildSide = BasicPartitionedBuildSide<BuildTuple>;

// The build side with the collection of Birler et al. and the 32-byte tuples of the paper.
using PaperPartitionedBuildSide = BasicPartitionedBuildSide<BuildTuple, PaperCollectionPolicy>;

}  // namespace dse

#endif  // DSE_PARTITIONED_BUILD_SIDE_H
