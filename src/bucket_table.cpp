#include "bucket_table.h"

#include <algorithm>  // std::max, std::ranges::fill
#include <atomic>     // std::atomic, std::memory_order_relaxed
#include <bit>        // std::bit_ceil, std::has_single_bit
#include <utility>    // std::move

namespace dse {

//______________________________________________________________________________________
template <typename BuildTupleType>
BasicBucketTable<BuildTupleType>::BasicBucketTable(JoinKey absent_key, std::size_t bucket_count,
                                                   std::size_t partition_bucket_count)
    : absent_key_{absent_key},
      bucket_shift_{64U - static_cast<unsigned>(std::countr_zero(bucket_count))},
      partition_mask_{partition_bucket_count - 1},
      buckets_{bucket_count},
      filters_{bucket_count} {
  assert((std::has_single_bit(bucket_count) && bucket_count >= 2) &&
         "The bucket count must be a power of two, at least 2.");
  assert((std::has_single_bit(partition_bucket_count) && partition_bucket_count <= bucket_count) &&
         "The bucket count of a partition must be a power of two that divides the number of all buckets.");
}

//______________________________________________________________________________________
template <typename BuildTupleType>
std::optional<BasicBucketTable<BuildTupleType>> BasicBucketTable<BuildTupleType>::try_build(
    const BasicPartitionedBuildSide<Tuple>& build_side, JoinKey absent_key, DuplicateKeys duplicate_keys,
    WorkerTeam& team) {
  // At least a third more places than tuples, so that between 37 and 75 % of the places are used.
  const std::size_t tuple_count = build_side.count_tuples();
  const std::size_t least_place_count = tuple_count + (tuple_count / 3) + 1;
  const std::size_t partition_count = build_side.get_partition_count().get_count();
  const std::size_t bucket_count = std::bit_ceil(
      std::max({(least_place_count + kPlacesPerBucket - 1) / kPlacesPerBucket, partition_count, std::size_t{2}}));
  BasicBucketTable table{absent_key, bucket_count, bucket_count / partition_count};
  std::atomic<bool> has_failed{false};
  team.run_jobs(partition_count, [&](std::size_t /*worker_index*/, std::size_t partition_index) {
    if (!has_failed.load(std::memory_order_relaxed) &&
        !table.build_partition(build_side, partition_index, duplicate_keys)) {
      has_failed.store(true, std::memory_order_relaxed);
    }
  });
  if (has_failed.load(std::memory_order_relaxed)) {
    return std::nullopt;
  }
  return std::optional<BasicBucketTable>{std::move(table)};
}

//______________________________________________________________________________________
template <typename BuildTupleType>
bool BasicBucketTable<BuildTupleType>::build_partition(const BasicPartitionedBuildSide<Tuple>& build_side,
                                                       std::size_t partition_index, DuplicateKeys duplicate_keys) {
  // A longer chain means that the hashes are distributed so unevenly that the probes would be slow.
  constexpr std::size_t kLongestChain = 32;
  const std::span<Bucket> buckets = buckets_.get_elements();
  Bucket free_bucket{};
  std::ranges::fill(free_bucket.places, Tuple{.key = absent_key_});
  std::ranges::fill(buckets.subspan(partition_index * (partition_mask_ + 1), partition_mask_ + 1), free_bucket);
  filters_.clear(partition_index * (partition_mask_ + 1), partition_mask_ + 1);

  bool is_complete = true;
  build_side.for_each_tuple(partition_index, [&](const Tuple& tuple) {
    assert(tuple.key != absent_key_ && "A build tuple must not have the key that marks free places.");
    if (!is_complete) {
      return;
    }
    const KeyHash hash = compute_key_hash(tuple.key);
    std::size_t bucket_index = get_first_bucket(hash);
    // A duplicate that is dropped or refused below has the tag of the first one, so it changes nothing.
    filters_.add(bucket_index, kBloomTagTable.get_tag(hash));
    for ([[maybe_unused]] const std::size_t chain_position : std::views::iota(std::size_t{0}, kLongestChain)) {
      Bucket& bucket = buckets[bucket_index];
      if (find_places(bucket, tuple.key) != 0) {
        is_complete = duplicate_keys == DuplicateKeys::kKeepOne;
        return;
      }
      if (const unsigned free_places = find_places(bucket, absent_key_); free_places != 0) {
        bucket.places[static_cast<std::size_t>(std::countr_zero(free_places))] = tuple;
        return;
      }
      bucket_index = get_next_bucket(bucket_index);
    }
    is_complete = false;  // The chain is too long.
  });
  return is_complete;
}

// The tables are compiled here for the tuple sizes in use.
template class BasicBucketTable<SizedBuildTuple<16>>;
template class BasicBucketTable<SizedBuildTuple<32>>;

}  // namespace dse
