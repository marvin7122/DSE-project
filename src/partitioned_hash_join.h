#ifndef DSE_PARTITIONED_HASH_JOIN_H
#define DSE_PARTITIONED_HASH_JOIN_H

#include <algorithm>  // std::min
#include <array>      // std::array
#include <cassert>    // assert
#include <cstddef>    // std::size_t
#include <numeric>    // std::exclusive_scan
#include <ranges>     // std::views::iota
#include <span>       // std::span, std::as_bytes, std::as_writable_bytes
#include <utility>    // std::exchange, std::move
#include <vector>     // std::vector

#include "hash_join.h"             // dse::JoinBuildTable, dse::hash_join, dse::parallel_hash_join
#include "join_tuple.h"            // dse::JoinedTuple, dse::ProbeTuple
#include "key_hash.h"              // dse::compute_key_hash
#include "partition_count.h"       // dse::PartitionCount
#include "streaming_store.h"       // dse::stream_cache_line, dse::finish_streaming_stores
#include "unchained_hash_table.h"  // dse::UnchainedHashTable
#include "uninitialized_array.h"   // dse::UninitializedArray
#include "worker_team.h"           // dse::WorkerTeam

namespace dse {

//______________________________________________________________________________________________________________________
// Represents the next tuples of every partition that wait until they fill one cache line of the target. A full line is
// written with streaming stores, so the processor does not read the line from memory first.
// Source: Balkesen et al., "Main-Memory Hash Joins on Multi-Core CPUs", ICDE 2013 (software write-combining buffers).
// Evidence: research/experiments/058-streaming-partitioning/.
class PartitionLineBuffers {
 private:
  static constexpr std::size_t kTuplesPerLine = 64 / sizeof(ProbeTuple);  // The number of tuples in a cache line.

  // Represents the waiting tuples of one partition.
  struct alignas(64) CacheLine {
    std::array<ProbeTuple, kTuplesPerLine> tuples{};  // `tuples[i]` goes to place `i` of the target line.
  };

  std::span<ProbeTuple> target_;  // The places of all partitions; the first one starts a cache line.
  std::vector<std::size_t>
      first_places_;                      // `first_places_[p]` = the first place of partition `p` that was not written.
  std::vector<std::size_t> next_places_;  // `next_places_[p]` = the place of the next tuple of partition `p`.
  std::vector<CacheLine> lines_;          // `lines_[p]` = the waiting tuples of partition `p`.

  //______________________________________________________________________________________
  // Copy the waiting tuples of partition `partition_index` with plain stores. The target line may be shared with
  // another partition or another worker, so only the places of these tuples are written.
  void copy_waiting_tuples(std::size_t partition_index) {
    std::size_t& first_place = first_places_[partition_index];
    const std::size_t end_place = next_places_[partition_index];
    assert(end_place - first_place <= kTuplesPerLine && "At most one cache line of tuples may wait.");
    for (; first_place < end_place; ++first_place) {
      target_[first_place] = lines_[partition_index].tuples[first_place % kTuplesPerLine];
    }
  }

  //______________________________________________________________________________________
  // Write the line of partition `partition_index`, whose last place was just filled.
  void write_line(std::size_t partition_index) {
    std::size_t& first_place = first_places_[partition_index];
    const std::size_t end_place = next_places_[partition_index];
    assert(end_place % kTuplesPerLine == 0 && "A line may only be written when its last place is filled.");
    if (end_place - first_place != kTuplesPerLine) {
      // The partition starts in the middle of this line.
      copy_waiting_tuples(partition_index);
      return;
    }
    const std::span<ProbeTuple> target_line = target_.subspan(first_place, kTuplesPerLine);
    stream_cache_line(std::as_bytes(std::span{lines_[partition_index].tuples}).first<64>(),
                      std::as_writable_bytes(target_line).first<64>());
    first_place = end_place;
  }

 public:
  //______________________________________________________________________________________
  // Construct empty buffers. `next_places[p]` = the place in `target` of the first tuple of partition `p`.
  // Requires: `target` starts at a cache line.
  PartitionLineBuffers(std::span<const std::size_t> next_places, std::span<ProbeTuple> target)
      : target_{target},
        first_places_(next_places.begin(), next_places.end()),
        next_places_(next_places.begin(), next_places.end()),
        lines_(next_places.size()) {}

  //______________________________________________________________________________________
  // Append `probe_tuple` to partition `partition_index`.
  void append(const ProbeTuple& probe_tuple, std::size_t partition_index) {
    std::size_t& next_place = next_places_[partition_index];
    assert(next_place < target_.size() && "The target must have a place for every tuple.");
    lines_[partition_index].tuples[next_place % kTuplesPerLine] = probe_tuple;
    ++next_place;
    if (next_place % kTuplesPerLine == 0) {
      write_line(partition_index);
    }
  }

  //______________________________________________________________________________________
  // Write all tuples that still wait. Another thread may read the target after synchronizing with this one.
  void finish() {
    for (const std::size_t partition_index : std::views::iota(std::size_t{0}, lines_.size())) {
      copy_waiting_tuples(partition_index);
    }
    finish_streaming_stores();
  }
};

//______________________________________________________________________________________________________________________
// Copy every tuple of `probe_tuples` to its partition in `target`, in order. `next_places[p]` = the place of the first
// tuple of partition `p`. Requires: `target` starts at a cache line and has a place for every tuple.
inline void scatter_probe_tuples(std::span<const ProbeTuple> probe_tuples, PartitionCount partition_count,
                                 std::span<const std::size_t> next_places, std::span<ProbeTuple> target) {
  assert(next_places.size() == partition_count.get_count() && "Every partition needs a first place.");
  PartitionLineBuffers line_buffers{next_places, target};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    line_buffers.append(probe_tuple, partition_count.get_partition_index(compute_key_hash(probe_tuple.key)));
  }
  line_buffers.finish();
}

//______________________________________________________________________________________________________________________
// Return a copy of `probe_tuples` that is ordered by hash partition. The tuples of one partition keep their order.
inline UninitializedArray<ProbeTuple> partition_probe_tuples(std::span<const ProbeTuple> probe_tuples,
                                                             PartitionCount partition_count) {
  // Nothing is assumed about the arguments: every key is legal, and an empty input yields an empty array.
  // The partitioning is a counting sort. First, `tuple_counts[p]` = the number of tuples of partition `p`.
  std::vector<std::size_t> tuple_counts(partition_count.get_count());
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    ++tuple_counts[partition_count.get_partition_index(compute_key_hash(probe_tuple.key))];
  }
  // `next_places[p]` = where the next tuple of partition `p` goes; at first the start of the partition.
  std::vector<std::size_t> next_places(tuple_counts.size());
  std::exclusive_scan(tuple_counts.begin(), tuple_counts.end(), next_places.begin(), std::size_t{0});

  UninitializedArray<ProbeTuple> partitioned_tuples{probe_tuples.size()};
  const std::span<ProbeTuple> places = partitioned_tuples.get_elements();
  // One worker does not reach the limit of the memory bandwidth, so `PartitionLineBuffers` would only cost time here.
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    std::size_t& next_place = next_places[partition_count.get_partition_index(compute_key_hash(probe_tuple.key))];
    places[next_place] = probe_tuple;
    ++next_place;
  }
  return partitioned_tuples;
}

//______________________________________________________________________________________________________________________
// Return the joined tuples of `hash_join` in the order of the hash partitions instead of the probe order.
//
// Idea: the highest hash bits select the partition as well as the directory slot, so the probes of one partition touch
// only one contiguous part of the directory and of the tuples. If this part fits into the L2 cache, each of its cache
// lines is loaded from memory once and not once per probe. The table itself stays one global table.
// Source: Manegold et al., "Optimizing Main-Memory Join on Modern Hardware", TKDE 2002 (radix partitioning), here for
// the probe side only.
template <JoinBuildTable Table>
[[nodiscard]] std::vector<JoinedTuple> partitioned_hash_join(const Table& table,
                                                             std::span<const ProbeTuple> probe_tuples,
                                                             PartitionCount partition_count) {
  // Nothing is assumed about the arguments, as in `hash_join`.
  const UninitializedArray<ProbeTuple> partitioned_tuples = partition_probe_tuples(probe_tuples, partition_count);
  return hash_join(table, partitioned_tuples.get_elements());
}

//______________________________________________________________________________________________________________________
// Return whether `partitioned_hash_join` is probably faster than `hash_join`, judged by the table size and by a sample
// of `probe_tuples`. It is faster if the probes load many different cache lines from outside of the L2 cache in random
// order. Evidence: research/experiments/036-partitioned-probe-join/ and research/experiments/056-choose-partitioning/.
inline bool should_partition_probe_side(const UnchainedHashTable& table, std::span<const ProbeTuple> probe_tuples) {
  // Nothing is assumed about the arguments: every key is legal, and an empty probe side is never partitioned.
  // Smaller tables have at most 4 MiB of directory and 15 MiB of tuples and stay close enough to the processor.
  constexpr std::size_t kLeastSlotCount = std::size_t{1} << 20U;
  constexpr std::size_t kSampleCount = 1024;
  // With fewer probes than half of the slots, too few probes share a cache line.
  const std::size_t slot_count = table.get_slot_count();
  if (slot_count < kLeastSlotCount || probe_tuples.size() < slot_count / 2) {
    return false;
  }
  // Every sample is a pair of neighboring probe tuples; the pairs are spread evenly over the probe side.
  std::size_t repeated_key_count = 0;
  std::size_t passed_filter_count = 0;
  for (const std::size_t sample_index : std::views::iota(std::size_t{0}, kSampleCount)) {
    const std::size_t tuple_index = sample_index * (probe_tuples.size() / kSampleCount);
    const std::span<const ProbeTuple, 2> neighbors = probe_tuples.subspan(tuple_index).first<2>();
    repeated_key_count += static_cast<std::size_t>(neighbors[0].key == neighbors[1].key);
    passed_filter_count += static_cast<std::size_t>(table.could_contain(neighbors[0].key));
  }
  // Repeated keys reuse the cache lines already, and a key that the filter rejects loads only one line.
  constexpr std::size_t kMostRepeatedKeyCount = kSampleCount / 4;
  constexpr std::size_t kLeastPassedFilterCount = kSampleCount / 4;
  return repeated_key_count < kMostRepeatedKeyCount && passed_filter_count >= kLeastPassedFilterCount;
}

//______________________________________________________________________________________________________________________
// Return the joined tuples of `hash_join` in an unspecified order. This freedom lets the join partition the probe side
// first where this is probably faster.
[[nodiscard]] inline std::vector<JoinedTuple> unordered_hash_join(const UnchainedHashTable& table,
                                                                  std::span<const ProbeTuple> probe_tuples) {
  constexpr std::size_t kPartitionCount = 1024;
  if (should_partition_probe_side(table, probe_tuples)) {
    return partitioned_hash_join(table, probe_tuples, PartitionCount::round_up(kPartitionCount));
  }
  return hash_join(table, probe_tuples);
}

//______________________________________________________________________________________________________________________
// Do the same as `partition_probe_tuples` with all workers of `team`. The result is the same for every worker count.
// Source: Balkesen et al., "Main-Memory Hash Joins on Multi-Core CPUs", ICDE 2013 (parallel radix partitioning).
inline UninitializedArray<ProbeTuple> partition_probe_tuples_in_parallel(std::span<const ProbeTuple> probe_tuples,
                                                                         PartitionCount partition_count,
                                                                         WorkerTeam& team) {
  // Nothing is assumed about the arguments, as in `partition_probe_tuples`.
  const std::size_t worker_count = team.get_worker_count();
  if (worker_count == 1) {
    return partition_probe_tuples(probe_tuples, partition_count);
  }
  // Worker `w` handles the same tuples in both steps: the ones from `w * tuples_per_worker` on.
  const std::size_t tuples_per_worker = (probe_tuples.size() + worker_count - 1) / worker_count;
  const auto get_worker_tuples = [probe_tuples, tuples_per_worker](std::size_t worker_index) {
    const std::size_t first_index = std::min(worker_index * tuples_per_worker, probe_tuples.size());
    return probe_tuples.subspan(first_index, std::min(tuples_per_worker, probe_tuples.size() - first_index));
  };

  // `places_of_worker[w][p]` = first the number of tuples of partition `p` that worker `w` has, then the place where
  // its next tuple of this partition goes. Every worker has a vector of its own, so that no two workers write to one
  // cache line.
  std::vector<std::vector<std::size_t>> places_of_worker(worker_count);
  team.run_on_every_worker([&](std::size_t worker_index) {
    std::vector<std::size_t> tuple_counts(partition_count.get_count());
    for (const ProbeTuple& probe_tuple : get_worker_tuples(worker_index)) {
      ++tuple_counts[partition_count.get_partition_index(compute_key_hash(probe_tuple.key))];
    }
    places_of_worker[worker_index] = std::move(tuple_counts);
  });
  // Within a partition, the tuples of an earlier worker come first, which keeps the order of the probe side.
  std::size_t next_place = 0;
  for (const std::size_t partition_index : std::views::iota(std::size_t{0}, partition_count.get_count())) {
    for (std::vector<std::size_t>& places : places_of_worker) {
      next_place += std::exchange(places[partition_index], next_place);
    }
  }
  assert(next_place == probe_tuples.size() && "The partitions must hold every probe tuple exactly once.");

  UninitializedArray<ProbeTuple> partitioned_tuples{probe_tuples.size()};
  const std::span<ProbeTuple> all_places = partitioned_tuples.get_elements();
  team.run_on_every_worker([&](std::size_t worker_index) {
    scatter_probe_tuples(get_worker_tuples(worker_index), partition_count, places_of_worker[worker_index], all_places);
  });
  return partitioned_tuples;
}

//______________________________________________________________________________________________________________________
// Return the joined tuples of `partitioned_hash_join`, computed by all workers of `team`, with one part per worker as
// in `parallel_hash_join`. Evidence: research/experiments/057-parallel-partitioned-join/.
template <JoinBuildTable Table>
[[nodiscard]] std::vector<std::vector<JoinedTuple>> parallel_partitioned_hash_join(
    const Table& table, std::span<const ProbeTuple> probe_tuples, PartitionCount partition_count, WorkerTeam& team) {
  // Nothing is assumed about the arguments, as in `parallel_hash_join`.
  const UninitializedArray<ProbeTuple> partitioned_tuples =
      partition_probe_tuples_in_parallel(probe_tuples, partition_count, team);
  return parallel_hash_join(table, partitioned_tuples.get_elements(), team);
}

}  // namespace dse

#endif  // DSE_PARTITIONED_HASH_JOIN_H
