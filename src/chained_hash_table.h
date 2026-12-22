#ifndef DSE_CHAINED_HASH_TABLE_H
#define DSE_CHAINED_HASH_TABLE_H

#include <atomic>   // std::atomic_ref
#include <cassert>  // assert
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <span>     // std::span
#include <vector>   // std::vector

#include "bloom_tag.h"            // dse::BloomTag, dse::kBloomTagTable
#include "join_tuple.h"           // dse::BuildTuple, dse::JoinKey, dse::Payload
#include "key_hash.h"             // dse::KeyHash, dse::compute_key_hash
#include "uninitialized_array.h"  // dse::UninitializedArray
#include "worker_team.h"          // dse::WorkerTeam

namespace dse {

// Represents a hash table with separate chaining: a join hash table that is built once from all build tuples and then
// only probed.
//
// Idea: each bucket holds a linked list (a chain) of the tuples whose keys hash to that bucket, so a lookup only
// compares the tuples of one chain.
//
// This is the competitor of the paper (Hyper, Leis et al. 2014; Birler et al., Section 3.4): the bucket head carries
// the same 16-bit Bloom filter as the unchained directory, and both tables use the same hash function, tag table and
// array type. The two tables then differ only in how the tuples of a bucket are found: by following one link per tuple
// here, by scanning one contiguous range in `UnchainedHashTable`. A chain needs no partitioning: several threads can
// link tuples into the same bucket with two atomic instructions.
template <typename Tuple>
class BasicChainedHashTable {
 private:
  // Represents one build tuple with its link; defined below, because it contains a `ChainLink`.
  struct ChainEntry;

  // Represents a link of a chain: either the address of an entry, or the end of the chain, encoded as address 0.
  class ChainLink {
   private:
    std::uint64_t address_bits_{0};  // The address of an entry, or 0.

    //______________________________________________________________________________________
    // Return the stored address, which is 0 at the end of a chain.
    [[nodiscard]] std::uint64_t read_address_bits() const { return address_bits_; }

   public:
    //______________________________________________________________________________________
    // Construct the end of a chain.
    ChainLink() = default;

    //______________________________________________________________________________________
    // Construct the link that `address_bits` encodes: the address of an entry, or 0 for the end of a chain.
    explicit ChainLink(std::uint64_t address_bits) : address_bits_{address_bits} {}

    //______________________________________________________________________________________
    // Return whether no entry follows.
    [[nodiscard]] bool is_end() const { return read_address_bits() == 0; }

    //______________________________________________________________________________________
    // Return the linked entry.
    // Requires: the link is not the end of a chain (`!is_end()`).
    [[nodiscard]] const ChainEntry& get_entry() const {
      assert(!is_end() && "get_entry() was called on the end of a chain, which links to no entry.");
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr): see `BucketHead`.
      return *reinterpret_cast<const ChainEntry*>(read_address_bits());
    }
  };

  // Represents one build tuple together with the rest of its chain: 32 bytes of tuple plus an 8-byte link.
  struct ChainEntry {
    Tuple tuple{};          // The build tuple.
    ChainLink next_link{};  // The next tuple of the same bucket, or the end of the chain.
  };

  // Represents the head of one bucket in 8 bytes: the address of the first entry of the chain in the upper 48 bits, and
  // the Bloom filter over the bucket's tuples in the lower 16 bits, the layout of Hyper's directory (paper, Section
  // 3.1). User-space addresses on x86-64 Linux fit into 48 bits. The all-zero head is an empty chain with an empty
  // filter.
  class BucketHead {
   private:
    static constexpr unsigned kFilterBitCount = 16;  // The number of low bits that hold the Bloom filter.
    static constexpr std::uint64_t kFilterMask = (std::uint64_t{1} << kFilterBitCount) - 1;  // Selects the filter.

    // Address in bits 16 to 63, filter in bits 0 to 15. Aligned for the atomic operations of the parallel build.
    alignas(std::atomic_ref<std::uint64_t>::required_alignment) std::uint64_t packed_bits_{0};

    //______________________________________________________________________________________
    // Return the upper 48 bits: the address of the first entry, or 0 if the chain is empty.
    [[nodiscard]] std::uint64_t unpack_address_bits() const { return packed_bits_ >> kFilterBitCount; }

    //______________________________________________________________________________________
    // Return the bits of `tag` that the filter lacks; 0 means that `tag` passes the filter.
    [[nodiscard]] std::uint64_t find_missing_tag_bits(BloomTag tag) const { return tag.bits & ~packed_bits_; }

    //______________________________________________________________________________________
    // Return a head with the address of `entry` and an empty filter.
    // Requires: the address fits into 48 bits.
    [[nodiscard]] static std::uint64_t pack_address(const ChainEntry& entry) {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the head stores the address as an integer.
      const auto address_bits = reinterpret_cast<std::uint64_t>(&entry);
      assert(address_bits >> (64U - kFilterBitCount) == 0 && "pack_address() got an address beyond 48 bits.");
      return address_bits << kFilterBitCount;
    }

    //______________________________________________________________________________________
    // Make `entry` the first of the chain and add `tag` to the filter with plain memory accesses.
    void link_alone(ChainEntry& entry, BloomTag tag) {
      entry.next_link = ChainLink{unpack_address_bits()};
      packed_bits_ = pack_address(entry) | (packed_bits_ & kFilterMask) | tag.bits;
    }

    //______________________________________________________________________________________
    // Make `entry` the first of the chain and add `tag` to the filter with atomic operations (Figure 11).
    //
    // The exchange gives every thread a different previous head, so no entry is lost. Between the exchange and the `or`
    // the filter lacks the tags of older entries, which is harmless because nobody probes during the build. The first
    // access is a write, as Section 3.5 recommends.
    void link_concurrently(ChainEntry& entry, BloomTag tag) {
      const std::atomic_ref<std::uint64_t> shared_bits{packed_bits_};
      const std::uint64_t previous_bits = shared_bits.exchange(pack_address(entry));
      entry.next_link = ChainLink{previous_bits >> kFilterBitCount};
      shared_bits.fetch_or((previous_bits & kFilterMask) | tag.bits);
    }

   public:
    //______________________________________________________________________________________
    // Construct the head of an empty bucket: no chain and an empty filter.
    BucketHead() = default;

    //______________________________________________________________________________________
    // Return the first link of the chain; the end of a chain if the bucket is empty.
    [[nodiscard]] ChainLink get_first_link() const { return ChainLink{unpack_address_bits()}; }

    //______________________________________________________________________________________
    // Return whether `tag` may belong to a tuple of this bucket: every bit of `tag` is set in the filter.
    // An empty bucket has an all-zero filter, so the test also rejects every empty bucket (see `BloomTag`).
    [[nodiscard]] bool could_contain(BloomTag tag) const { return find_missing_tag_bits(tag) == 0; }

    //______________________________________________________________________________________
    // Make `entry` the first of the chain and add `tag` to the filter, so that a probe finds the tuple of `entry`.
    // Requires: no other thread accesses this head.
    void push_front(ChainEntry& entry, BloomTag tag) { link_alone(entry, tag); }

    //______________________________________________________________________________________
    // Do the same as `push_front` while other threads call `push_front_concurrently` on this head.
    void push_front_concurrently(ChainEntry& entry, BloomTag tag) { link_concurrently(entry, tag); }
  };

  // The number of high hash bits that are shifted out to obtain the bucket index: `64 - log2(bucket count)`.
  // At least 32, so that the bucket bits never overlap the tag bits 21 to 31 (see `BloomTagTable::get_tag`).
  unsigned bucket_shift_;
  // One head per bucket, indexed by the bucket index. The size is a power of two, at least 2.
  UninitializedArray<BucketHead> bucket_heads_;
  UninitializedArray<ChainEntry> entries_;  // All build tuples, in the order of the build side.

  //______________________________________________________________________________________
  // Return the bucket count for `tuple_count` tuples: the next power of two, at least 2, so that a bucket holds at
  // most one tuple on average.
  // Requires: the bucket count is at most `2^32`, so that bucket bits and tag bits do not overlap.
  [[nodiscard]] static std::size_t bucket_count_for(std::size_t tuple_count);

  //______________________________________________________________________________________
  // Return the bucket index of `hash`: its `64 - bucket_shift_` highest bits.
  [[nodiscard]] std::size_t get_bucket_index(KeyHash hash) const { return hash.bits >> bucket_shift_; }

  //______________________________________________________________________________________
  // Return the head of the bucket that `hash` selects.
  [[nodiscard]] BucketHead get_bucket_head(KeyHash hash) const {
    return bucket_heads_.get_elements()[get_bucket_index(hash)];
  }

  //______________________________________________________________________________________
  // Construct a table with room for `tuple_count` tuples. Neither array is written yet, so that the threads that build
  // the table are the first ones to access its memory.
  explicit BasicChainedHashTable(std::size_t tuple_count);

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
      const ChainEntry& entry = link.get_entry();

      // Different keys can share a bucket, so every entry of the chain is compared.
      if (entry.tuple.key == key) {
        on_match(entry.tuple.payload);
      }
      link = entry.next_link;
    }
  }

 public:
  //______________________________________________________________________________________
  // Construct the table from all tuples of the build side with the calling thread alone.
  // The table copies the tuples; `build_tuples` may be destroyed afterward.
  // Requires: `build_tuples.size() <= 2^32`, so that bucket bits and tag bits do not overlap.
  explicit BasicChainedHashTable(std::span<const Tuple> build_tuples);

  //______________________________________________________________________________________
  // Construct the table from all tuples of the build side; the workers of `team` share the work.
  // Requires: `build_tuples.size() <= 2^32`, as above.
  BasicChainedHashTable(std::span<const Tuple> build_tuples, WorkerTeam& team);

  ~BasicChainedHashTable() = default;  // DESTRUCTOR

  // The links of a copied table would still point into the entries of the original table.
  BasicChainedHashTable(const BasicChainedHashTable&) = delete;             // COPY-CONSTRUCTOR
  BasicChainedHashTable& operator=(const BasicChainedHashTable&) = delete;  // COPY-ASSIGNMENT

  // A moved-from table may only be destroyed or assigned to.
  BasicChainedHashTable(BasicChainedHashTable&&) noexcept = default;             // MOVE-CONSTRUCTOR
  BasicChainedHashTable& operator=(BasicChainedHashTable&&) noexcept = default;  // MOVE-ASSIGNMENT

  //______________________________________________________________________________________
  // Call `on_match` with the payload of every tuple whose key equals `key`, in chain order, with the Bloom filter
  // tested first, so that a query operator can materialize matches inside the probe instead of allocating one
  // vector per probe key through `lookup`. Defined here, next to the private probe, so that a caller with a probe
  // loop can inline the probe.
  template <typename OnMatch>
  void for_each_match(JoinKey key, OnMatch on_match) const {
    // Nothing is assumed about the arguments: every key is legal, and `on_match` is only called.
    // The second explicit template argument selects the private filtered probe over this overload.
    for_each_match<true, OnMatch>(key, on_match);
  }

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

// The table with the 32-byte tuples of the paper.
using ChainedHashTable = BasicChainedHashTable<BuildTuple>;

}  // namespace dse

#endif  // DSE_CHAINED_HASH_TABLE_H
