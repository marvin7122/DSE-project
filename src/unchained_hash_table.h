#ifndef DSE_UNCHAINED_HASH_TABLE_H
#define DSE_UNCHAINED_HASH_TABLE_H

#include <cassert>  // assert
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <memory>   // std::to_address
#include <span>     // std::span
#include <vector>   // std::vector

#include "bloom_tag.h"               // dse::BloomTag, dse::kBloomTagTable
#include "join_tuple.h"              // dse::BuildTuple, dse::JoinKey, dse::Payload
#include "key_hash.h"                // dse::KeyHash, dse::compute_key_hash
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::PartitionedBuildSide
#include "uninitialized_array.h"     // dse::UninitializedArray
#include "worker_team.h"             // dse::WorkerTeam

namespace dse {

// Represents the unchained hash table of Birler et al. (DaMoN 2024): a join hash table that is built once from all
// build tuples and then only probed.
//
// Idea: the build sorts the tuples by directory slot with a counting sort, so that the tuples of one slot lie next to
// each other in one array (an adjacency array, the layout of compressed sparse row graphs). A slot then needs no
// chain: the directory entry of slot `s` stores where the range of slot `s` ends, and the entry of slot `s - 1`
// stores where it begins. A probe scans one contiguous range instead of following one pointer per tuple, so
// duplicates cost a sequential read instead of a cache miss each (Figure 2, Figure 3 of the paper).
//
// The lower 16 bits of every directory entry hold a Bloom filter over the tuples of the slot, so that most probes
// without a match stop after reading one directory entry (Figure 4, Figure 6).
//
// As in the paper, a directory entry stores the range end as an address, so that a probe needs no address computation.
// Source: Birler et al., Section 3.1 and Figure 4.
// Evidence: research/experiments/002-directory-addresses/ab.csv (probe_hit_m1_ns: 16.01 -> 14.34).
//
// The addresses point into `tuples_`, so the table cannot be copied; a move keeps them valid, because a moved
// array hands over its storage.
template <typename Tuple>
class BasicUnchainedHashTable {
 private:
  // Represents one directory entry: the end address of the tuple range of one slot in the upper 48 bits, and the
  // Bloom filter of the slot in the lower 16 bits (Section 3.1). User-space addresses on x86-64 Linux fit into 48 bits.
  //
  // During the build, the upper 48 bits first hold the number of bytes that the tuples of the slot occupy, then the
  // start address of the range, and at the end the end address of the range (see `build()`).
  class DirectoryEntry {
   private:
    static constexpr unsigned kFilterBitCount = 16;  // The number of low bits that hold the Bloom filter.
    static constexpr std::uint64_t kFilterMask = (std::uint64_t{1} << kFilterBitCount) - 1;  // Selects the filter.
    // One past the largest address or byte count that fits into the upper 48 bits.
    static constexpr std::uint64_t kAddressLimit = std::uint64_t{1} << (64U - kFilterBitCount);

    std::uint64_t packed_bits_{0};  // Address or byte count in bits 16 to 63, Bloom filter in bits 0 to 15.

    //______________________________________________________________________________________
    // Return the upper 48 bits: an address, or a byte count while the build counts tuples.
    [[nodiscard]] std::uint64_t unpack_upper_bits() const { return packed_bits_ >> kFilterBitCount; }

    //______________________________________________________________________________________
    // Return the bits of `tag` that the filter lacks; 0 means that `tag` passes the filter.
    [[nodiscard]] std::uint64_t find_missing_tag_bits(BloomTag tag) const { return tag.bits & ~packed_bits_; }

    //______________________________________________________________________________________
    // Add the bits of `tag` to the filter, keeping the upper 48 bits.
    void merge_into_filter(BloomTag tag) { packed_bits_ |= tag.bits; }

    //______________________________________________________________________________________
    // Store `upper_bits` in the upper 48 bits, keeping the filter.
    // Requires: `upper_bits` fits into 48 bits.
    void pack_upper_bits(std::uint64_t upper_bits) {
      assert(upper_bits < kAddressLimit && "pack_upper_bits() got an address that does not fit into 48 bits.");
      packed_bits_ = (upper_bits << kFilterBitCount) | (packed_bits_ & kFilterMask);
    }

    //______________________________________________________________________________________
    // Add the size of one tuple to the upper 48 bits in place (Figure 10, lines 6 and 23); one addition suffices,
    // because the upper bits cannot carry into the filter.
    // Requires: the sum still fits into 48 bits.
    void add_tuple_size() {
      assert(unpack_upper_bits() + sizeof(Tuple) < kAddressLimit &&
             "add_tuple_size() would overflow the 48 bits that hold the address.");
      packed_bits_ += std::uint64_t{sizeof(Tuple)} << kFilterBitCount;
    }

   public:
    //______________________________________________________________________________________
    // Construct an entry with byte count 0 and an empty filter, so that every slot starts with no tuples.
    DirectoryEntry() = default;

    //______________________________________________________________________________________
    // Return the number of bytes that the counted tuples of the slot occupy.
    // Requires: the build is still counting, so that the upper 48 bits hold no address yet.
    [[nodiscard]] std::uint64_t get_counted_byte_count() const { return unpack_upper_bits(); }

    //______________________________________________________________________________________
    // Return the address that the entry holds: the end of the slot's range once the table is built.
    // The raw pointer is dictated by the layout, which packs the address and the filter into one 64-bit word.
    [[nodiscard]] Tuple* get_tuple_address() const {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr): see above.
      return reinterpret_cast<Tuple*>(unpack_upper_bits());
    }

    //______________________________________________________________________________________
    // Return whether `tag` may belong to a tuple of this slot: every bit of `tag` is set in the filter.
    //
    // `find_missing_tag_bits` computes `tag & ~filter`; on x86 with BMI1 this is one `andn`
    // (Figure 6, line 5). An empty slot has an all-zero filter, and every tag has 4 set bits, so the same test also
    // rejects every empty slot without a separate check.
    [[nodiscard]] bool could_contain(BloomTag tag) const { return find_missing_tag_bits(tag) == 0; }

    //______________________________________________________________________________________
    // Count one more tuple of this slot and add its `tag` to the filter, so that the tuple passes `could_contain`.
    void count_tuple(BloomTag tag) {
      add_tuple_size();
      merge_into_filter(tag);
    }

    //______________________________________________________________________________________
    // Move the address past the tuple that was just copied to it, keeping the filter.
    void advance_past_tuple() { add_tuple_size(); }

    //______________________________________________________________________________________
    // Replace the upper 48 bits by `tuple_address`, keeping the filter.
    // Requires: `tuple_address` fits into 48 bits.
    void set_tuple_address(std::uint64_t tuple_address) { pack_upper_bits(tuple_address); }
  };

  // Represents the sizes of the two arrays of a table. Only `size_for` creates it.
  struct TableSize {
    std::size_t tuple_count{};  // The number of build tuples.
    std::size_t slot_count{};   // The number of directory slots without the sentinel; a power of two, at least 2.
  };

  // The number of high hash bits that are shifted out to obtain the slot index: `64 - log2(slot count)`.
  // At least 32, so that the slot bits never overlap the tag bits 21 to 31 (see `BloomTagTable::get_tag`).
  unsigned slot_shift_;

  // `directory_[s + 1]` = the entry of slot `s`; its address is the end of the slot's range in `tuples_`.
  // `directory_[0]` is a sentinel whose address is always the start of `tuples_`: it is the range end of the imaginary
  // slot `-1`, so that slot 0 reads its range start like every other slot, without a branch (Section 3.3.3).
  UninitializedArray<DirectoryEntry> directory_;

  // All build tuples, ordered by slot; the tuples of slot `s` occupy the addresses
  // `[directory_[s].get_tuple_address(), directory_[s + 1].get_tuple_address())`.
  //
  // Optimization E003: the storage is not zeroed first, because `build()` writes every tuple exactly once.
  // Source: Birler et al., Section 3.5 (the first access to fresh memory should be a write).
  // Evidence: research/experiments/003-uninitialized-tuple-storage/ab.csv.
  UninitializedArray<Tuple> tuples_;

  //______________________________________________________________________________________
  // Return the slot count for `tuple_count` tuples: `2^ceil(log2(1.125 * tuple_count))`, at least 2, so that the
  // expected load factor is about 0.65 (Figure 7). It is at least the partition count, so that every partition covers
  // whole slots.
  // Requires: the slot count is at most `2^32`, so that slot bits and tag bits do not overlap.
  [[nodiscard]] static std::size_t slot_count_for(std::size_t tuple_count, PartitionCount partition_count);

  //______________________________________________________________________________________
  // Return the slot index of `hash`: its `64 - slot_shift_` highest bits.
  [[nodiscard]] std::size_t get_slot_index(KeyHash hash) const { return hash.bits >> slot_shift_; }

  //______________________________________________________________________________________
  // Return the number of slots: the directory holds one entry per slot plus the sentinel.
  [[nodiscard]] std::size_t count_directory_slots() const { return directory_.get_elements().size() - 1; }

  //______________________________________________________________________________________
  // Return the sizes of a table for `tuple_count` tuples.
  [[nodiscard]] static TableSize size_for(std::size_t tuple_count, PartitionCount partition_count);

  //______________________________________________________________________________________
  // Construct a table of `table_size`. Neither array is written yet, so that the thread that builds a range of slots is
  // the first one to access its memory.
  explicit BasicUnchainedHashTable(TableSize table_size);

  //______________________________________________________________________________________
  // Let the sentinel entry mark the start of `tuples_`.
  void set_sentinel();

  //______________________________________________________________________________________
  // Build the directory entries in `slot_entries` and copy their tuples into `slot_tuples`, ordered by slot. Different
  // ranges of slots share no memory, so that several threads can build one range each without synchronization.
  //
  // `for_each_tuple(visit)` calls `visit` with every build tuple of these slots, in the same order on every call.
  // Requires: `slot_entries` is a part of `directory_` without the sentinel, `slot_tuples` is the part of `tuples_`
  // behind the tuples of all earlier slots, and it has as many elements as `for_each_tuple` visits tuples.
  template <typename ForEachTuple>
  void build_slot_range(std::span<DirectoryEntry> slot_entries, std::span<Tuple> slot_tuples,
                        ForEachTuple for_each_tuple);

  //______________________________________________________________________________________
  // Build the whole table from `build_side`; the workers of `team` build one partition each at a time.
  // Requires: the table was sized for `build_side`, and the sentinel is set.
  void build_partitions(const BasicPartitionedBuildSide<Tuple>& build_side, WorkerTeam& team);

  //______________________________________________________________________________________
  // Return the partition count for a build with one thread: partitions of at most 128 KiB of tuples on average.
  //
  // Optimization E009: partitions that fit into the L2 cache together with their directory range are built with few
  // cache misses, which saves more time than the additional copy of every tuple costs.
  // Source: Birler et al., Section 4 (partitions that exceed the lower-level caches slow down the copy).
  // Evidence: research/experiments/009-partition-single-threaded-build/ab.csv.
  [[nodiscard]] static PartitionCount partition_count_for(std::span<const Tuple> build_tuples);

  //______________________________________________________________________________________
  // Return the entry of the slot that `hash` selects.
  [[nodiscard]] DirectoryEntry get_slot_entry(KeyHash hash) const {
    return directory_.get_elements()[get_slot_index(hash) + 1];
  }

  //______________________________________________________________________________________
  // Return the tuples of the slot that `hash` selects, in `tuples_` order.
  [[nodiscard]] std::span<const Tuple> get_slot_tuples(KeyHash hash) const {
    const std::size_t slot_index = get_slot_index(hash);
    // The entry before the slot's own entry holds the range start (the sentinel `directory_[0]` for slot 0).
    const Tuple* const range_start = directory_.get_elements()[slot_index].get_tuple_address();
    const Tuple* const range_end = directory_.get_elements()[slot_index + 1].get_tuple_address();
    [[maybe_unused]] const std::span<const Tuple> all_tuples = tuples_.get_elements();  // Read by the assert only.
    assert((all_tuples.data() <= range_start && range_start <= range_end &&
            range_end <= std::to_address(all_tuples.end())) &&
           "get_slot_tuples() read a slot range that is reversed or lies outside the tuple array.");
    return std::span<const Tuple>{range_start, range_end};
  }

  //______________________________________________________________________________________
  // Call `on_match` with the payload of every tuple whose key equals `key`, so that every query reuses one probe.
  //
  // This is the probe of Figure 4: one shift for the slot, one load for the entry, the Bloom filter test, and only
  // if the test passes, a scan over the contiguous range of the slot. `kUseFilter = false` skips the filter test, for
  // the ablation of Figure 5; an empty slot then yields an empty range, so the result stays the same.
  template <bool kUseFilter, typename OnMatch>
  void for_each_match(JoinKey key, OnMatch on_match) const {
    const KeyHash hash = compute_key_hash(key);
    if constexpr (kUseFilter) {
      if (!get_slot_entry(hash).could_contain(kBloomTagTable.get_tag(hash))) {
        return;
      }
    }

    // Different keys can share a slot, so every tuple of the range is compared.
    for (const Tuple& slot_tuple : get_slot_tuples(hash)) {
      if (slot_tuple.key == key) {
        on_match(slot_tuple.payload);
      }
    }
  }

 public:
  //______________________________________________________________________________________
  // Construct the table from all tuples of the build side, so that it can be probed afterward.
  // The table copies the tuples; `build_tuples` may be destroyed afterward.
  // Requires: `build_tuples.size() <= 2^32 / 1.125`, so that the directory has at most `2^32` slots.
  explicit BasicUnchainedHashTable(std::span<const Tuple> build_tuples);

  //______________________________________________________________________________________
  // Construct the table from `build_side`; the workers of `team` build one partition each at a time (Section 3.3).
  // The table copies the tuples; `build_side` may be destroyed afterward.
  // Requires: `build_side` holds at most `2^32 / 1.125` tuples.
  BasicUnchainedHashTable(const BasicPartitionedBuildSide<Tuple>& build_side, WorkerTeam& team);

  ~BasicUnchainedHashTable() = default;  // DESTRUCTOR

  // A copied directory would still point into the tuple array of the original table.
  BasicUnchainedHashTable(const BasicUnchainedHashTable&) = delete;             // COPY-CONSTRUCTOR
  BasicUnchainedHashTable& operator=(const BasicUnchainedHashTable&) = delete;  // COPY-ASSIGNMENT

  // A moved-from table may only be destroyed or assigned to.
  BasicUnchainedHashTable(BasicUnchainedHashTable&&) noexcept = default;             // MOVE-CONSTRUCTOR
  BasicUnchainedHashTable& operator=(BasicUnchainedHashTable&&) noexcept = default;  // MOVE-ASSIGNMENT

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
  // Return whether the Bloom filter of the slot of `key` lets `key` pass: `false` proves that `key` has no match;
  // `true` for a key without a match is a false positive. Exposed to measure the false-positive rate (Figure 7).
  [[nodiscard]] bool could_contain(JoinKey key) const;

  //______________________________________________________________________________________
  // Return the number of directory slots, a power of two.
  [[nodiscard]] std::size_t get_slot_count() const;
};

// The table with the 32-byte tuples of the paper.
using UnchainedHashTable = BasicUnchainedHashTable<BuildTuple>;

}  // namespace dse

#endif  // DSE_UNCHAINED_HASH_TABLE_H
