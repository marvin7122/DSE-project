#include "partitioned_build_side.h"

#include <algorithm>   // std::min, std::ranges::fold_left
#include <functional>  // std::plus
#include <limits>      // std::numeric_limits
#include <ranges>      // std::views::iota

namespace dse {

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
auto BasicTupleCollector<Tuple, CollectionPolicy>::take_small_chunk() -> SmallChunk& {
  if (free_small_chunks_.empty()) {
    free_small_chunks_ = large_chunks_.emplace_back(kSmallChunksPerLargeChunk).get_elements();
  }
  SmallChunk& small_chunk = free_small_chunks_.front();
  free_small_chunks_ = free_small_chunks_.subspan(1);
  return small_chunk;
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
void BasicTupleCollector<Tuple, CollectionPolicy>::add_small_chunk(std::size_t partition_index) {
  assert(free_tuples_[partition_index].empty() && "add_small_chunk() got a partition whose last chunk is not full.");
  SmallChunk& new_chunk = take_small_chunk();
  std::optional<ChunkList>& chunk_list = chunk_lists_[partition_index];
  if (chunk_list.has_value()) {
    chunk_list->last_chunk.get().next_chunk = new_chunk;
    chunk_list->last_chunk = new_chunk;
    chunk_list->tuple_count_before_last_chunk += kTuplesPerSmallChunk;
  } else {
    chunk_list = ChunkList{.first_chunk = new_chunk, .last_chunk = new_chunk};
  }
  free_tuples_[partition_index] = new_chunk.tuples;
  write_modes_[partition_index] =
      large_chunks_.size() > cached_large_chunk_count_ ? WriteMode::kStreaming : WriteMode::kCached;
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
void BasicTupleCollector<Tuple, CollectionPolicy>::stream_or_wait(const Tuple& tuple, std::size_t partition_index) {
  const std::span<Tuple> free_tuples = free_tuples_[partition_index];
  assert(write_modes_[partition_index] == WriteMode::kStreaming && !free_tuples.empty() &&
         "stream_or_wait() needs a chunk in streaming mode with a free place.");
  if constexpr (!kTwoTuplesPerCacheLine) {
    stream_tuple(tuple, free_tuples.front());
  } else if (has_waiting_tuple(partition_index)) {
    stream_tuple(waiting_tuples_[partition_index], get_waiting_place(partition_index));
    stream_tuple(tuple, free_tuples.front());
  } else if (free_tuples.size() == 1) {
    // The last cache line of a chunk holds one tuple and the link to the next chunk, so no second tuple will come.
    free_tuples.front() = tuple;
  } else {
    waiting_tuples_[partition_index] = tuple;
  }
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
void BasicTupleCollector<Tuple, CollectionPolicy>::write_waiting_tuples() {
  for (const std::size_t partition_index : std::views::iota(std::size_t{0}, waiting_tuples_.size())) {
    if (has_waiting_tuple(partition_index)) {
      get_waiting_place(partition_index) = waiting_tuples_[partition_index];
    }
  }
  finish_streaming_stores();
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
std::size_t BasicTupleCollector<Tuple, CollectionPolicy>::cached_large_chunk_count_for(std::size_t worker_count) {
  assert(worker_count >= 1 && "cached_large_chunk_count_for() needs at least one worker to share the cache.");
  if constexpr (!CollectionPolicy::kUseStreamingStores) {
    // The collection of Birler et al. knows no non-temporal stores, so its limit is never reached.
    return std::numeric_limits<std::size_t>::max();
  }
  // Optimization E028: 1 to 3 workers keep ordinary stores even beyond the L3 cache, because the skipped
  // read-for-ownership does not pay while the memory bandwidth is far from saturated (E024: large builds with
  // 1 and 2 threads lost 5 to 15 % since E011, with 4 threads and more the streaming stores win). The limit is
  // never reached, so every chunk of such a worker stays in `WriteMode::kCached`.
  if (worker_count < 4) {
    return std::numeric_limits<std::size_t>::max();
  }
  // The L3 cache of the benchmark server (Ryzen 9 7950X): 32 MiB for 8 cores; workers 8 to 15 have a second one.
  constexpr std::size_t kLevel3CacheBytes = std::size_t{32} << 20U;
  constexpr std::size_t kCoresPerLevel3Cache = 8;
  constexpr std::size_t kLargeChunkBytes = kSmallChunksPerLargeChunk * sizeof(SmallChunk);
  return kLevel3CacheBytes / kLargeChunkBytes / std::min(worker_count, kCoresPerLevel3Cache);
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
BasicTupleCollector<Tuple, CollectionPolicy>::BasicTupleCollector(PartitionCount partition_count,
                                                                  std::size_t worker_count)
    : partition_count_{partition_count},
      free_tuples_(partition_count.get_count()),
      write_modes_(partition_count.get_count(), WriteMode::kCached),
      chunk_lists_(partition_count.get_count()),
      waiting_tuples_(partition_count.get_count()),
      cached_large_chunk_count_{cached_large_chunk_count_for(worker_count)} {}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
void BasicPartitionedBuildSide<Tuple, CollectionPolicy>::collect_in_parallel(std::span<const Tuple> build_tuples,
                                                                             WorkerTeam& team) {
  assert(collectors_.size() == team.get_worker_count() && "collect_in_parallel() needs one collector per worker.");
  // A worker takes 4'096 tuples at a time (128 KiB for the tuple of the paper). In a query, the operators below the
  // join deliver such pieces.
  constexpr std::size_t kTuplesPerJob = 4096;
  const std::size_t job_count = (build_tuples.size() + kTuplesPerJob - 1) / kTuplesPerJob;

  team.run_jobs(job_count, [this, build_tuples, kTuplesPerJob](std::size_t worker_index, std::size_t job_index) {
    BasicTupleCollector<Tuple, CollectionPolicy>& collector = collectors_[worker_index];
    const std::span<const Tuple> remaining_tuples = build_tuples.subspan(job_index * kTuplesPerJob);
    for (const Tuple& tuple : remaining_tuples.first(std::min(kTuplesPerJob, remaining_tuples.size()))) {
      collector.collect(tuple);
    }
  });
  finish_collecting(team);
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
void BasicPartitionedBuildSide<Tuple, CollectionPolicy>::collect_ranges_in_parallel(
    std::span<const std::span<const Tuple>> tuple_ranges, WorkerTeam& team) {
  assert(collectors_.size() == team.get_worker_count() && "Every worker needs exactly one collector.");
  team.run_jobs(tuple_ranges.size(), [this, tuple_ranges](std::size_t worker_index, std::size_t range_index) {
    BasicTupleCollector<Tuple, CollectionPolicy>& collector = collectors_[worker_index];
    for (const Tuple& tuple : tuple_ranges[range_index]) {
      collector.collect(tuple);
    }
  });
  finish_collecting(team);
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
void BasicPartitionedBuildSide<Tuple, CollectionPolicy>::finish_collecting(WorkerTeam& team) {
  assert(collectors_.size() == team.get_worker_count() && "Every worker needs exactly one collector.");
  // The end of this step synchronizes the workers, so that each one can read the tuples of the others.
  team.run_on_every_worker([this](std::size_t worker_index) { collectors_[worker_index].finish_collecting(); });
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
std::vector<BasicTupleCollector<Tuple, CollectionPolicy>>
BasicPartitionedBuildSide<Tuple, CollectionPolicy>::create_collectors(PartitionCount partition_count,
                                                                      std::size_t worker_count) {
  // In place, one by one: the fill constructor of `std::vector` would copy a collector, which owns memory.
  std::vector<BasicTupleCollector<Tuple, CollectionPolicy>> collectors{};
  collectors.reserve(worker_count);
  for ([[maybe_unused]] const std::size_t worker_index : std::views::iota(std::size_t{0}, worker_count)) {
    collectors.emplace_back(partition_count, worker_count);
  }
  return collectors;
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
BasicPartitionedBuildSide<Tuple, CollectionPolicy>::BasicPartitionedBuildSide(std::span<const Tuple> build_tuples,
                                                                              PartitionCount partition_count,
                                                                              WorkerTeam& team)
    : partition_count_{partition_count}, collectors_{create_collectors(partition_count, team.get_worker_count())} {
  collect_in_parallel(build_tuples, team);
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
BasicPartitionedBuildSide<Tuple, CollectionPolicy>::BasicPartitionedBuildSide(
    std::span<const std::span<const Tuple>> tuple_ranges, PartitionCount partition_count, WorkerTeam& team)
    : partition_count_{partition_count}, collectors_{create_collectors(partition_count, team.get_worker_count())} {
  collect_ranges_in_parallel(tuple_ranges, team);
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
std::size_t BasicPartitionedBuildSide<Tuple, CollectionPolicy>::count_tuples() const {
  return std::ranges::fold_left(count_tuples_per_partition(), std::size_t{0}, std::plus<>{});
}

//______________________________________________________________________________________
template <typename Tuple, typename CollectionPolicy>
std::vector<std::size_t> BasicPartitionedBuildSide<Tuple, CollectionPolicy>::count_tuples_per_partition() const {
  std::vector<std::size_t> tuple_counts(read_partition_count().get_count());
  for (const BasicTupleCollector<Tuple, CollectionPolicy>& collector : view_collectors()) {
    for (const std::size_t partition_index : std::views::iota(std::size_t{0}, tuple_counts.size())) {
      tuple_counts[partition_index] += collector.get_tuple_count(partition_index);
    }
  }
  return tuple_counts;
}

// The tables are compiled here for every size that `SizedBuildTuple` allows.
template class BasicTupleCollector<SizedBuildTuple<32>>;
template class BasicTupleCollector<SizedBuildTuple<16>>;
template class BasicTupleCollector<SizedBuildTuple<64>>;
template class BasicTupleCollector<SizedBuildTuple<128>>;
template class BasicTupleCollector<SizedBuildTuple<256>>;
template class BasicPartitionedBuildSide<SizedBuildTuple<32>>;
template class BasicPartitionedBuildSide<SizedBuildTuple<16>>;
template class BasicPartitionedBuildSide<SizedBuildTuple<64>>;
template class BasicPartitionedBuildSide<SizedBuildTuple<128>>;
template class BasicPartitionedBuildSide<SizedBuildTuple<256>>;
template class BasicTupleCollector<NarrowBuildTuple>;
template class BasicPartitionedBuildSide<NarrowBuildTuple>;
template class BasicTupleCollector<SizedBuildTuple<32>, PaperCollectionPolicy>;
template class BasicPartitionedBuildSide<SizedBuildTuple<32>, PaperCollectionPolicy>;

}  // namespace dse
