#ifndef DSE_CHAINED_HASH_TABLE_H
#define DSE_CHAINED_HASH_TABLE_H

#include <cassert>  // assert
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <limits>   // std::numeric_limits
#include <vector>   // std::vector

#include "bloom_tag.h"   // dse::BloomTag, dse::kBloomTagTable
#include "join_tuple.h"  // dse::BuildTuple, dse::JoinKey, dse::Payload
#include "key_hash.h"    // dse::KeyHash, dse::compute_key_hash

namespace dse {

// Represents a hash table with separate chaining that maps a join key to all payloads inserted under that key.
//
// The idea: each bucket holds a linked list (a chain) of the tuples whose keys hash to that bucket, so a lookup only
// compares the tuples of one chain. All tuples live in one array, and a link is a position in that array.
//
// This is the competitor of the paper (Hyper, Leis et al. 2014): the bucket head carries the same 16-bit Bloom
// filter as the unchained directory, and both tables use the same hash function and tag table. The two tables then
// differ only in how the tuples of a bucket are found: by following one link per tuple here, by scanning one
// contiguous range in `UnchainedHashTable`.
class ChainedHashTable {
 private:
  // Represents a link of a chain: either the position of an entry in `entries_`, or the end of the chain.
  // The end is encoded as the largest position, which keeps a link at 8 bytes.
  class ChainLink {
   private:
    // The position that stands for the end of a chain; no array of entries is large enough to use this position.
    static constexpr std::size_t kEndOfChain = std::numeric_limits<std::size_t>::max();

    std::size_t entry_position_{kEndOfChain};  // Position in `entries_`, or `kEndOfChain`.

    //______________________________________________________________________________________
    // Return the stored position, which is `kEndOfChain` at the end of a chain.
    [[nodiscard]] std::size_t read_stored_position() const { return entry_position_; }

   public:
    //______________________________________________________________________________________
    // Construct the end of a chain.
    ChainLink() = default;

    //______________________________________________________________________________________
    // Construct a link to the entry at `entry_position`.
    explicit ChainLink(std::size_t entry_position) : entry_position_{entry_position} {
      assert(entry_position != kEndOfChain && "ChainLink() got the position that is reserved for the end of a chain.");
    }

    //______________________________________________________________________________________
    // Return whether no entry follows.
    [[nodiscard]] bool is_end() const { return read_stored_position() == kEndOfChain; }

    //______________________________________________________________________________________
    // Return the position of the linked entry.
    // Requires: the link is not the end of a chain (`!is_end()`).
    [[nodiscard]] std::size_t get_entry_position() const {
      assert(!is_end() && "get_entry_position() was called on the end of a chain, which links to no entry.");
      return read_stored_position();
    }
  };

  // Represents the head of one bucket in 8 bytes: the first link of the chain in the upper 48 bits, and the Bloom
  // filter over the bucket's tuples in the lower 16 bits, the layout of Hyper's directory (paper, Section 3.1).
  //
  // The upper 48 bits store `entry position + 1`, so that the all-zero head is an empty chain with an empty filter;
  // a `std::vector` of heads therefore starts with every bucket empty.
  class BucketHead {
   private:
    static constexpr unsigned kFilterBitCount = 16;  // The number of low bits that hold the Bloom filter.
    static constexpr std::uint64_t kFilterMask = (std::uint64_t{1} << kFilterBitCount) - 1;  // Selects the filter.
    // One past the largest `entry position + 1` that fits into the upper 48 bits.
    static constexpr std::uint64_t kLinkLimit = std::uint64_t{1} << (64U - kFilterBitCount);

    std::uint64_t packed_bits_{0};  // `first entry position + 1` (0 = empty chain) in bits 16 to 63, filter in 0 to 15.

    //______________________________________________________________________________________
    // Return `first entry position + 1`, or 0 if the chain is empty.
    [[nodiscard]] std::uint64_t read_stored_link() const { return packed_bits_ >> kFilterBitCount; }

    //______________________________________________________________________________________
    // Return the bits of `tag` that the filter lacks; 0 means that `tag` passes the filter.
    [[nodiscard]] std::uint64_t find_missing_tag_bits(BloomTag tag) const { return tag.bits & ~packed_bits_; }

    //______________________________________________________________________________________
    // Make the entry at `entry_position` the first of the chain, keeping the filter.
    // Requires: `entry_position + 1` fits into 48 bits.
    void replace_first_link(std::size_t entry_position) {
      assert(entry_position + 1 < kLinkLimit &&
             "replace_first_link() got an entry position that does not fit into 48 bits.");
      packed_bits_ = ((std::uint64_t{entry_position} + 1) << kFilterBitCount) | (packed_bits_ & kFilterMask);
    }

    //______________________________________________________________________________________
    // Add the bits of `tag` to the filter, keeping the link.
    void merge_into_filter(BloomTag tag) { packed_bits_ |= tag.bits; }

   public:
    //______________________________________________________________________________________
    // Construct the head of an empty bucket: no chain and an empty filter.
    BucketHead() = default;

    //______________________________________________________________________________________
    // Return the first link of the chain; the end of a chain if the bucket is empty.
    [[nodiscard]] ChainLink get_first_link() const {
      const std::uint64_t stored_link = read_stored_link();
      return stored_link == 0 ? ChainLink{} : ChainLink{stored_link - 1};
    }

    //______________________________________________________________________________________
    // Return whether `tag` may belong to a tuple of this bucket: every bit of `tag` is set in the filter.
    // An empty bucket has an all-zero filter, so the test also rejects every empty bucket (see `BloomTag`).
    [[nodiscard]] bool could_contain(BloomTag tag) const { return find_missing_tag_bits(tag) == 0; }

    //______________________________________________________________________________________
    // Make the entry at `entry_position` the first of the chain and add `tag` to the filter, so that a probe finds
    // the new tuple.
    // Requires: `entry_position + 1` fits into 48 bits.
    void push_front(std::size_t entry_position, BloomTag tag) {
      replace_first_link(entry_position);
      merge_into_filter(tag);
    }
  };

  // Represents one inserted tuple together with the rest of its chain: 32 bytes of tuple plus an 8-byte link.
  struct ChainEntry {
    BuildTuple tuple{};     // The inserted tuple.
    ChainLink next_link{};  // The next tuple of the same bucket, or the end of the chain.
  };

  // The number of high hash bits that are shifted out to obtain the bucket index: `64 - log2(bucket count)`.
  // At least 32, so that the bucket bits never overlap the tag bits 21 to 31 (see `BloomTagTable::get_tag`).
  unsigned bucket_shift_;
  // One head per bucket, indexed by the bucket index; every bucket starts empty. The size is a power of two, >= 2.
  std::vector<BucketHead> bucket_heads_;
  std::vector<ChainEntry> entries_{};  // All inserted tuples, in insertion order.

  //______________________________________________________________________________________
  // Return the bucket count for `expected_tuple_count` tuples: the next power of two, at least 2, so that a bucket
  // holds at most one expected tuple on average.
  // Requires: the bucket count is at most `2^32`, so that bucket bits and tag bits do not overlap.
  [[nodiscard]] static std::size_t bucket_count_for(std::size_t expected_tuple_count);

  //______________________________________________________________________________________
  // Return the bucket index of `hash`: its `64 - bucket_shift_` highest bits.
  [[nodiscard]] std::size_t get_bucket_index(KeyHash hash) const { return hash.bits >> bucket_shift_; }

  //______________________________________________________________________________________
  // Return the head of the bucket that `hash` selects.
  [[nodiscard]] BucketHead get_bucket_head(KeyHash hash) const { return bucket_heads_[get_bucket_index(hash)]; }

  //______________________________________________________________________________________
  // Store `tuple` and make it the first entry of the chain of its bucket.
  void prepend(const BuildTuple& tuple);

  //______________________________________________________________________________________
  // Call `on_match` with the payload of every tuple stored under `key`. `kUseFilter = false` skips the Bloom filter
  // test, for the ablation of Figure 5; an empty bucket then yields an empty chain, so the result stays the same.
  template <bool kUseFilter, typename OnMatch>
  void for_each_match(JoinKey key, OnMatch on_match) const {
    const KeyHash hash = compute_key_hash(key);
    const BucketHead bucket_head = get_bucket_head(hash);
    if constexpr (kUseFilter) {
      if (!bucket_head.could_contain(kBloomTagTable.get_tag(hash))) {
        return;
      }
    }

    ChainLink link = bucket_head.get_first_link();
    while (!link.is_end()) {
      assert(link.get_entry_position() < entries_.size() && "A chain links to a position behind the last entry.");
      const ChainEntry& entry = entries_[link.get_entry_position()];

      // Different keys can share a bucket, so every entry of the chain is compared.
      if (entry.tuple.key == key) {
        on_match(entry.tuple.payload);
      }
      link = entry.next_link;
    }
  }

 public:
  //______________________________________________________________________________________
  // Construct an empty table with enough buckets for `expected_tuple_count` tuples.
  // More tuples can be inserted; the chains then become longer.
  explicit ChainedHashTable(std::size_t expected_tuple_count);

  //______________________________________________________________________________________
  // Add `payload` under `key`, keeping every payload that is already stored under `key`; the carried columns of the
  // stored tuple are zero.
  void insert(JoinKey key, Payload payload);

  //______________________________________________________________________________________
  // Add `tuple`, keeping every tuple that is already stored under the same key.
  void insert(const BuildTuple& tuple);

  //______________________________________________________________________________________
  // Return all payloads stored under `key`, in no particular order; empty if `key` was never inserted.
  [[nodiscard]] std::vector<Payload> lookup(JoinKey key) const;

  //______________________________________________________________________________________
  // Return the number of tuples stored under `key`, without allocating memory.
  [[nodiscard]] std::size_t count_matches(JoinKey key) const;

  //______________________________________________________________________________________
  // Return the same count as `count_matches`, but without testing the Bloom filter first, so that the benchmark of
  // Figure 5 can measure what the filter saves.
  [[nodiscard]] std::size_t count_matches_without_filter(JoinKey key) const;

  //______________________________________________________________________________________
  // Return whether the Bloom filter of the bucket of `key` lets `key` pass: `false` proves that `key` has no match.
  [[nodiscard]] bool could_contain(JoinKey key) const;
};

}  // namespace dse

#endif  // DSE_CHAINED_HASH_TABLE_H
