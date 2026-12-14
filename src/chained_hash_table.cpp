#include "chained_hash_table.h"

#include <algorithm>  // std::max
#include <bit>        // std::bit_ceil, std::countr_zero, std::has_single_bit

namespace dse {

//______________________________________________________________________________________
std::size_t ChainedHashTable::bucket_count_for(std::size_t expected_tuple_count) {
  const std::size_t bucket_count = std::bit_ceil(std::max(expected_tuple_count, std::size_t{2}));
  assert(bucket_count <= (std::size_t{1} << 32U) &&
         "bucket_count_for() got so many tuples that the bucket bits would overlap the Bloom tag bits 21 to 31.");
  return bucket_count;
}

//______________________________________________________________________________________
ChainedHashTable::ChainedHashTable(std::size_t expected_tuple_count)
    : bucket_shift_{64U - static_cast<unsigned>(std::countr_zero(bucket_count_for(expected_tuple_count)))},
      bucket_heads_(bucket_count_for(expected_tuple_count)) {
  entries_.reserve(expected_tuple_count);
  assert(std::has_single_bit(bucket_heads_.size()) && "The bucket count must be a power of two.");
}

//______________________________________________________________________________________
void ChainedHashTable::prepend(const BuildTuple& tuple) {
  // The same hash as `UnchainedHashTable`: the highest bits pick the bucket, bits 21 to 31 pick the tag.
  const KeyHash hash = compute_key_hash(tuple.key);
  BucketHead& bucket_head = bucket_heads_[get_bucket_index(hash)];

  // The new entry takes over the old chain, then becomes the head of the bucket.
  entries_.push_back(ChainEntry{.tuple = tuple, .next_link = bucket_head.get_first_link()});
  bucket_head.push_front(entries_.size() - 1, kBloomTagTable.get_tag(hash));
}

//______________________________________________________________________________________
void ChainedHashTable::insert(JoinKey key, Payload payload) {
  // Nothing is assumed about the arguments: every key and payload is legal.
  prepend(BuildTuple{.key = key, .payload = payload});
}

//______________________________________________________________________________________
void ChainedHashTable::insert(const BuildTuple& tuple) {
  // Nothing is assumed about the argument: every tuple is legal.
  prepend(tuple);
}

//______________________________________________________________________________________
std::vector<Payload> ChainedHashTable::lookup(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::vector<Payload> matching_payloads{};
  for_each_match<true>(key, [&matching_payloads](Payload payload) { matching_payloads.push_back(payload); });
  return matching_payloads;
}

//______________________________________________________________________________________
std::size_t ChainedHashTable::count_matches(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::size_t matching_tuple_count = 0;
  for_each_match<true>(key, [&matching_tuple_count](Payload) { ++matching_tuple_count; });
  return matching_tuple_count;
}

//______________________________________________________________________________________
std::size_t ChainedHashTable::count_matches_without_filter(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::size_t matching_tuple_count = 0;
  for_each_match<false>(key, [&matching_tuple_count](Payload) { ++matching_tuple_count; });
  return matching_tuple_count;
}

//______________________________________________________________________________________
bool ChainedHashTable::could_contain(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  const KeyHash hash = compute_key_hash(key);
  return get_bucket_head(hash).could_contain(kBloomTagTable.get_tag(hash));
}

}  // namespace dse
