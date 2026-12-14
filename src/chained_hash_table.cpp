#include "chained_hash_table.h"

#include <algorithm>  // std::max, std::min, std::ranges::fill
#include <bit>        // std::bit_ceil, std::countr_zero
#include <ranges>     // std::views::zip

namespace dse {

//______________________________________________________________________________________
template <typename Tuple>
std::size_t BasicChainedHashTable<Tuple>::bucket_count_for(std::size_t tuple_count) {
  const std::size_t bucket_count = std::bit_ceil(std::max(tuple_count, std::size_t{2}));
  assert(bucket_count <= (std::size_t{1} << 32U) &&
         "bucket_count_for() got so many tuples that the bucket bits would overlap the Bloom tag bits 21 to 31.");
  return bucket_count;
}

//______________________________________________________________________________________
template <typename Tuple>
BasicChainedHashTable<Tuple>::BasicChainedHashTable(std::size_t tuple_count)
    : bucket_shift_{64U - static_cast<unsigned>(std::countr_zero(bucket_count_for(tuple_count)))},
      bucket_heads_(bucket_count_for(tuple_count)),
      entries_(tuple_count) {}

//______________________________________________________________________________________
template <typename Tuple>
BasicChainedHashTable<Tuple>::BasicChainedHashTable(std::span<const Tuple> build_tuples)
    : BasicChainedHashTable(build_tuples.size()) {
  const std::span<BucketHead> bucket_heads = bucket_heads_.get_elements();
  std::ranges::fill(bucket_heads, BucketHead{});
  for (auto&& [entry, build_tuple] : std::views::zip(entries_.get_elements(), build_tuples)) {
    entry.tuple = build_tuple;
    // The same hash as `UnchainedHashTable`: the highest bits pick the bucket, bits 21 to 31 pick the tag.
    const KeyHash hash = compute_key_hash(build_tuple.key);
    bucket_heads[get_bucket_index(hash)].push_front(entry, kBloomTagTable.get_tag(hash));
  }
}

//______________________________________________________________________________________
template <typename Tuple>
BasicChainedHashTable<Tuple>::BasicChainedHashTable(std::span<const Tuple> build_tuples, WorkerTeam& team)
    : BasicChainedHashTable(build_tuples.size()) {
  const std::span<BucketHead> bucket_heads = bucket_heads_.get_elements();
  const std::span<ChainEntry> entries = entries_.get_elements();

  // A worker takes 4'096 tuples or heads at a time, as in `PartitionedBuildSide`.
  constexpr std::size_t kElementsPerJob = 4096;
  const auto run_on_slices = [&team, kElementsPerJob](std::size_t element_count, auto process_slice) {
    team.run_jobs((element_count + kElementsPerJob - 1) / kElementsPerJob,
                  [&](std::size_t /*worker_index*/, std::size_t job_index) {
                    const std::size_t first_index = job_index * kElementsPerJob;
                    process_slice(first_index, std::min(kElementsPerJob, element_count - first_index));
                  });
  };

  // Step 1: copy the tuples. In a query, the number of tuples and thus the size of the directory is known only after
  // all tuples have arrived, so copying and linking are separate passes, as in the unchained build.
  run_on_slices(build_tuples.size(), [&](std::size_t first_index, std::size_t element_count) {
    for (auto&& [entry, build_tuple] : std::views::zip(entries.subspan(first_index, element_count),
                                                       build_tuples.subspan(first_index, element_count))) {
      entry.tuple = build_tuple;
    }
  });

  // Step 2: make every bucket empty.
  run_on_slices(bucket_heads.size(), [&](std::size_t first_index, std::size_t element_count) {
    std::ranges::fill(bucket_heads.subspan(first_index, element_count), BucketHead{});
  });

  // Step 3: link every tuple into its bucket. Two workers may meet at the same bucket.
  run_on_slices(entries.size(), [&](std::size_t first_index, std::size_t element_count) {
    for (ChainEntry& entry : entries.subspan(first_index, element_count)) {
      const KeyHash hash = compute_key_hash(entry.tuple.key);
      bucket_heads[get_bucket_index(hash)].push_front_concurrently(entry, kBloomTagTable.get_tag(hash));
    }
  });
}

//______________________________________________________________________________________
template <typename Tuple>
std::vector<Payload> BasicChainedHashTable<Tuple>::lookup(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::vector<Payload> matching_payloads{};
  for_each_match<true>(key, [&matching_payloads](Payload payload) { matching_payloads.push_back(payload); });
  return matching_payloads;
}

//______________________________________________________________________________________
template <typename Tuple>
std::size_t BasicChainedHashTable<Tuple>::count_matches(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::size_t matching_tuple_count = 0;
  for_each_match<true>(key, [&matching_tuple_count](Payload) { ++matching_tuple_count; });
  return matching_tuple_count;
}

//______________________________________________________________________________________
template <typename Tuple>
std::size_t BasicChainedHashTable<Tuple>::count_matches_without_filter(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::size_t matching_tuple_count = 0;
  for_each_match<false>(key, [&matching_tuple_count](Payload) { ++matching_tuple_count; });
  return matching_tuple_count;
}

//______________________________________________________________________________________
template <typename Tuple>
bool BasicChainedHashTable<Tuple>::could_contain(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  const KeyHash hash = compute_key_hash(key);
  return get_bucket_head(hash).could_contain(kBloomTagTable.get_tag(hash));
}

// The tables are compiled here for every size that `SizedBuildTuple` allows.
template class BasicChainedHashTable<SizedBuildTuple<32>>;
template class BasicChainedHashTable<SizedBuildTuple<64>>;
template class BasicChainedHashTable<SizedBuildTuple<128>>;
template class BasicChainedHashTable<SizedBuildTuple<256>>;

}  // namespace dse
