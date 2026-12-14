#ifndef DSE_UNCHAINED_HASH_TABLE_H
#define DSE_UNCHAINED_HASH_TABLE_H

#include <cassert>  // assert
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <span>     // std::span
#include <vector>   // std::vector

#include "bloom_tag.h"   // dse::BloomTag, dse::kBloomTagTable
#include "join_tuple.h"  // dse::BuildTuple, dse::JoinKey, dse::Payload
#include "key_hash.h"    // dse::KeyHash, dse::compute_key_hash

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
// Deviation from the paper: a directory entry stores the range end as a position in `tuples_` rather than as a
// pointer. A position is independent of where the allocator places the array, which keeps the table copyable and the
// build testable; switching to pointers saves one address computation per probe and is a later, measured change.
class UnchainedHashTable {
 private:
  // Represents one directory entry: the end of the tuple range of one slot in the upper 48 bits, and the Bloom filter
  // of the slot in the lower 16 bits.
  //
  // During the build, the upper 48 bits first count the tuples of the slot, then hold the start of the range, and at
  // the end hold the end of the range (see `build()`).
  class DirectoryEntry {
   private:
    static constexpr unsigned kFilterBitCount = 16;  // The number of low bits that hold the Bloom filter.
    static constexpr std::uint64_t kFilterMask = (std::uint64_t{1} << kFilterBitCount) - 1;  // Selects the filter.
    // One past the largest range position that fits into the upper 48 bits.
    static constexpr std::uint64_t kPositionLimit = std::uint64_t{1} << (64U - kFilterBitCount);

    std::uint64_t packed_bits_{0};  // Range position in bits 16 to 63, Bloom filter in bits 0 to 15.

    //______________________________________________________________________________________
    // Return the range position without the filter bits.
    [[nodiscard]] std::size_t unpack_range_position() const { return packed_bits_ >> kFilterBitCount; }

    //______________________________________________________________________________________
    // Return the bits of `tag` that the filter lacks; 0 means that `tag` passes the filter.
    [[nodiscard]] std::uint64_t find_missing_tag_bits(BloomTag tag) const { return tag.bits & ~packed_bits_; }

    //______________________________________________________________________________________
    // Add the bits of `tag` to the filter, keeping the range position.
    void merge_into_filter(BloomTag tag) { packed_bits_ |= tag.bits; }

    //______________________________________________________________________________________
    // Store `range_position` in the upper 48 bits, keeping the filter.
    // Requires: `range_position` fits into 48 bits.
    void pack_range_position(std::size_t range_position) {
      assert(range_position < kPositionLimit && "pack_range_position() got a position that does not fit into 48 bits.");
      packed_bits_ = (std::uint64_t{range_position} << kFilterBitCount) | (packed_bits_ & kFilterMask);
    }

    //______________________________________________________________________________________
    // Add one to the range position in place, which is one addition because the position occupies the highest bits.
    // Requires: the increased position still fits into 48 bits.
    void advance_range_position() {
      assert(unpack_range_position() + 1 < kPositionLimit &&
             "advance_range_position() would overflow the 48 bits that hold the range position.");
      packed_bits_ += std::uint64_t{1} << kFilterBitCount;
    }

   public:
    //______________________________________________________________________________________
    // Construct an entry with range position 0 and an empty filter, so that every slot starts with no tuples.
    DirectoryEntry() = default;

    //______________________________________________________________________________________
    // Return the range position that the upper 48 bits hold.
    [[nodiscard]] std::size_t get_range_position() const { return unpack_range_position(); }

    //______________________________________________________________________________________
    // Return whether `tag` may belong to a tuple of this slot: every bit of `tag` is set in the filter.
    //
    // `find_missing_tag_bits` computes `tag & ~filter`; on x86 with BMI1 this is one `andn`
    // (Figure 6, line 5). An empty slot has an all-zero filter, and every tag has 4 set bits, so the same test also
    // rejects every empty slot without a separate check.
    [[nodiscard]] bool could_contain(BloomTag tag) const { return find_missing_tag_bits(tag) == 0; }

    //______________________________________________________________________________________
    // Add `tag` to the filter, so that the tuple that `tag` belongs to passes `could_contain`.
    void add_tag(BloomTag tag) { merge_into_filter(tag); }

    //______________________________________________________________________________________
    // Increase the range position by one, keeping the filter: count one more tuple, or move the range start past the
    // tuple that was just copied.
    // Requires: the increased position still fits into 48 bits.
    void increment_range_position() { advance_range_position(); }

    //______________________________________________________________________________________
    // Replace the range position by `range_position`, keeping the filter.
    // Requires: `range_position` fits into 48 bits.
    void set_range_position(std::size_t range_position) { pack_range_position(range_position); }
  };

  // The number of high hash bits that are shifted out to obtain the slot index: `64 - log2(slot count)`.
  // At least 32, so that the slot bits never overlap the tag bits 21 to 31 (see `BloomTagTable::get_tag`).
  unsigned slot_shift_;

  // `directory_[s + 1]` = the entry of slot `s`; its range position is the end of the slot's range in `tuples_`.
  // `directory_[0]` is a sentinel whose range position is always 0: it is the range end of the imaginary slot `-1`,
  // so that slot 0 reads its range start like every other slot, without a branch (Section 3.3.3).
  std::vector<DirectoryEntry> directory_;

  // All build tuples, ordered by slot; the tuples of slot `s` occupy the positions
  // `[directory_[s].get_range_position(), directory_[s + 1].get_range_position())`.
  std::vector<BuildTuple> tuples_;

  //______________________________________________________________________________________
  // Return the slot count for `tuple_count` tuples: `2^ceil(log2(1.125 * tuple_count))`, at least 2, so that the
  // expected load factor is about 0.65 (Figure 7).
  // Requires: the slot count is at most `2^32`, so that slot bits and tag bits do not overlap.
  [[nodiscard]] static std::size_t slot_count_for(std::size_t tuple_count);

  //______________________________________________________________________________________
  // Return the slot index of `hash`: its `64 - slot_shift_` highest bits.
  [[nodiscard]] std::size_t get_slot_index(KeyHash hash) const { return hash.bits >> slot_shift_; }

  //______________________________________________________________________________________
  // Return the number of slots: the directory holds one entry per slot plus the sentinel.
  [[nodiscard]] std::size_t count_directory_slots() const { return directory_.size() - 1; }

  //______________________________________________________________________________________
  // Copy `build_tuples` into `tuples_` ordered by slot and fill `directory_`, so that every slot knows its range.
  // Requires: `directory_` holds `slot count + 1` default entries and `tuples_` is empty.
  void build(std::span<const BuildTuple> build_tuples);

  //______________________________________________________________________________________
  // Return the entry of the slot that `hash` selects.
  [[nodiscard]] DirectoryEntry get_slot_entry(KeyHash hash) const { return directory_[get_slot_index(hash) + 1]; }

  //______________________________________________________________________________________
  // Return the tuples of the slot that `hash` selects, in `tuples_` order.
  [[nodiscard]] std::span<const BuildTuple> get_slot_tuples(KeyHash hash) const {
    const std::size_t slot_index = get_slot_index(hash);
    // The entry before the slot's own entry holds the range start (the sentinel `directory_[0]` for slot 0).
    const std::size_t range_start = directory_[slot_index].get_range_position();
    const std::size_t range_end = directory_[slot_index + 1].get_range_position();
    assert((range_start <= range_end && range_end <= tuples_.size()) &&
           "get_slot_tuples() read a slot range that is reversed or ends behind the last tuple.");
    return std::span<const BuildTuple>{tuples_}.subspan(range_start, range_end - range_start);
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
    for (const BuildTuple& slot_tuple : get_slot_tuples(hash)) {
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
  explicit UnchainedHashTable(std::span<const BuildTuple> build_tuples);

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

}  // namespace dse

#endif  // DSE_UNCHAINED_HASH_TABLE_H
