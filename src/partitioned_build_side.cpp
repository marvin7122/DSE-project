#include "partitioned_build_side.h"

#include <algorithm>   // std::min, std::ranges::fold_left
#include <functional>  // std::plus
#include <ranges>      // std::views::iota

namespace dse {

//______________________________________________________________________________________
TupleCollector::SmallChunk& TupleCollector::take_small_chunk() {
  if (free_small_chunks_.empty()) {
    free_small_chunks_ = large_chunks_.emplace_back(kSmallChunksPerLargeChunk).get_elements();
  }
  SmallChunk& small_chunk = free_small_chunks_.front();
  free_small_chunks_ = free_small_chunks_.subspan(1);
  return small_chunk;
}

//______________________________________________________________________________________
void TupleCollector::add_small_chunk(Partition& partition) {
  assert(partition.free_tuples.empty() && "add_small_chunk() got a partition whose last chunk is not full.");
  SmallChunk& new_chunk = take_small_chunk();
  if (partition.chunk_list.has_value()) {
    partition.chunk_list->last_chunk.get().next_chunk = new_chunk;
    partition.chunk_list->last_chunk = new_chunk;
    partition.chunk_list->tuple_count_before_last_chunk += kTuplesPerSmallChunk;
  } else {
    partition.chunk_list = ChunkList{.first_chunk = new_chunk, .last_chunk = new_chunk};
  }
  partition.free_tuples = new_chunk.tuples;
}

//______________________________________________________________________________________
TupleCollector::TupleCollector(PartitionCount partition_count)
    : partition_count_{partition_count}, partitions_(partition_count.get_count()) {}

//______________________________________________________________________________________
void PartitionedBuildSide::collect_in_parallel(std::span<const BuildTuple> build_tuples, WorkerTeam& team) {
  assert(collectors_.size() == team.get_worker_count() && "collect_in_parallel() needs one collector per worker.");
  // A worker takes 4'096 tuples at a time (128 KiB). In a query, the operators below the join deliver such pieces.
  constexpr std::size_t kTuplesPerJob = 4096;
  const std::size_t job_count = (build_tuples.size() + kTuplesPerJob - 1) / kTuplesPerJob;

  team.run_jobs(job_count, [this, build_tuples, kTuplesPerJob](std::size_t worker_index, std::size_t job_index) {
    TupleCollector& collector = collectors_[worker_index];
    const std::span<const BuildTuple> remaining_tuples = build_tuples.subspan(job_index * kTuplesPerJob);
    for (const BuildTuple& tuple : remaining_tuples.first(std::min(kTuplesPerJob, remaining_tuples.size()))) {
      collector.collect(tuple);
    }
  });
}

//______________________________________________________________________________________
PartitionedBuildSide::PartitionedBuildSide(std::span<const BuildTuple> build_tuples, PartitionCount partition_count,
                                           WorkerTeam& team)
    : partition_count_{partition_count}, collectors_{} {
  // In place, one by one: the fill constructor of `std::vector` would copy a collector, which owns memory.
  collectors_.reserve(team.get_worker_count());
  for ([[maybe_unused]] const std::size_t worker_index : std::views::iota(std::size_t{0}, team.get_worker_count())) {
    collectors_.emplace_back(partition_count);
  }
  collect_in_parallel(build_tuples, team);
}

//______________________________________________________________________________________
std::size_t PartitionedBuildSide::count_tuples() const {
  return std::ranges::fold_left(count_tuples_per_partition(), std::size_t{0}, std::plus<>{});
}

//______________________________________________________________________________________
std::vector<std::size_t> PartitionedBuildSide::count_tuples_per_partition() const {
  std::vector<std::size_t> tuple_counts(read_partition_count().get_count());
  for (const TupleCollector& collector : view_collectors()) {
    for (const std::size_t partition_index : std::views::iota(std::size_t{0}, tuple_counts.size())) {
      tuple_counts[partition_index] += collector.get_tuple_count(partition_index);
    }
  }
  return tuple_counts;
}

}  // namespace dse
