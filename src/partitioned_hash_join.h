#ifndef DSE_PARTITIONED_HASH_JOIN_H
#define DSE_PARTITIONED_HASH_JOIN_H

#include <cstddef>  // std::size_t
#include <numeric>  // std::exclusive_scan
#include <span>     // std::span
#include <vector>   // std::vector

#include "hash_join.h"            // dse::JoinBuildTable, dse::hash_join
#include "join_tuple.h"           // dse::JoinedTuple, dse::ProbeTuple
#include "key_hash.h"             // dse::compute_key_hash
#include "partition_count.h"      // dse::PartitionCount
#include "uninitialized_array.h"  // dse::UninitializedArray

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

}  // namespace dse

#endif  // DSE_PARTITIONED_HASH_JOIN_H
