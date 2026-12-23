#ifndef DSE_PARTITIONED_HASH_JOIN_H
#define DSE_PARTITIONED_HASH_JOIN_H

#include <cstddef>  // std::size_t
#include <numeric>  // std::exclusive_scan
#include <ranges>   // std::views::iota
#include <span>     // std::span
#include <vector>   // std::vector

#include "hash_join.h"             // dse::JoinBuildTable, dse::hash_join
#include "join_tuple.h"            // dse::JoinedTuple, dse::ProbeTuple
#include "key_hash.h"              // dse::compute_key_hash
#include "partition_count.h"       // dse::PartitionCount
#include "unchained_hash_table.h"  // dse::UnchainedHashTable
#include "uninitialized_array.h"   // dse::UninitializedArray

namespace dse {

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

}  // namespace dse

#endif  // DSE_PARTITIONED_HASH_JOIN_H
