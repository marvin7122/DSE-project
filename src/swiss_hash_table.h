#ifndef DSE_SWISS_HASH_TABLE_H
#define DSE_SWISS_HASH_TABLE_H

#include <emmintrin.h>  // __m128i, _mm_cmpeq_epi8, _mm_loadu_si128, _mm_movemask_epi8, _mm_set1_epi8 (SSE2)

#include <bit>      // std::bit_cast, std::countr_zero
#include <cassert>  // assert
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint8_t, std::uint32_t
#include <span>     // std::span
#include <vector>   // std::vector

#include "join_tuple.h"           // dse::BuildTuple, dse::JoinKey, dse::Payload
#include "key_hash.h"             // dse::KeyHash, dse::compute_key_hash
#include "uninitialized_array.h"  // dse::UninitializedArray

namespace dse {

// Represents a hash table in the Swiss-table layout: a join hash table that is built once from all build tuples
// with the calling thread alone and then only probed. It is the third competitor of this project, after the
// chained table and the Robin Hood table (experiment 042; the build is single-threaded in this first version).
//
// Idea: the slots form groups of 16 (a group is also called a chunk in Folly's F14, which uses 14 slots). Two
// arrays describe the table: one control byte per slot, which is either the empty marker `0x80` or a 7-bit
// fragment (H2) of the hash of the stored key, and the tuples themselves. The highest hash bits (H1) select the
// home group, and later groups follow at the triangular offsets 0, 1, 3, 6, 10 and so on. One SSE2 comparison
// tests all 16 control bytes of a group against the H2 of a probe key at once and yields every candidate slot of
// the group as one bit mask, so a probe without a match reads only control bytes and never a 32-byte tuple
// (Abseil, "Swiss Tables Design Notes", 2017). Only candidates pay the full key comparison. SSE2 belongs to the
// x86-64 baseline and this project already requires SSE4.2 for the `crc32` instruction, so the probe needs no
// runtime dispatch between instruction sets.
//
// Hash bits: H1 is the highest `log2(group count)` bits, as in the other tables, and H2 is bits 25 to 31, the
// highest 7 bits of the lower 32-bit half. The two ranges are disjoint while there are at most `2^32` groups,
// the same bound that separates the directory slots from the Bloom tag bits 21 to 31 (`bloom_tag.h`). The hash
// carries only 32 bits of entropy (`key_hash.h`), so with more than about `2^25` groups H2 cannot be fully
// independent of H1; that raises the false-candidate rate but never the result, because every candidate is
// checked by its full key.
//
// Duplicates are independent slots, unlike in Abseil's tables and in F14, which hold one entry per key. Every
// duplicate of a key takes the first empty slot of the first group of the key's triangular sequence that still
// has one, so the duplicates of one key lie in successive groups of that sequence, mixed with other keys. A
// probe therefore checks every H2 candidate of every group it visits and stops only after the first group that
// contains at least one empty byte. Stopping at the first matching candidate, or at an empty slot while
// candidates of the same group remain unchecked, is the unique-key rule and would silently drop duplicates that
// lie behind that point.
//
// A copied table would have to copy slots that were never written (the empty ones), so copies are deleted; the
// layout holds no address of its own storage, so a move keeps every group index valid.
class SwissHashTable {
 private:
  static constexpr std::size_t kSlotsPerGroup = 16;         // The number of slots compared by one SSE2 instruction.
  static constexpr std::uint8_t kEmptyControlByte = 0x80U;  // The control byte of a free slot; H2 values are below it.
  static constexpr unsigned kH2Shift = 25;  // H2 is hash bits 25 to 31: the top 7 bits of the lower 32-bit half.

  // Represents the 7-bit fragment of a key hash (H2) that the control byte of an occupied slot stores.
  struct H2Tag {
    std::uint8_t bits{};  // The fragment, at most 127, so the highest bit separates it from `kEmptyControlByte`.

    // Compare two fragments by value.
    friend bool operator==(const H2Tag&, const H2Tag&) = default;
  };

  // The number of high hash bits that are shifted out to obtain the home group: `64 - log2(group count)`.
  // At least 32, so that the group bits never overlap the H2 bits 25 to 31.
  unsigned group_shift_;
  // One control byte per slot, indexed by the slot index: `kEmptyControlByte`, or the H2 of the stored key. The
  // size is `kSlotsPerGroup` times a power of two, and at least one byte is `kEmptyControlByte`, so that every
  // walk over the groups ends.
  UninitializedArray<std::uint8_t> control_bytes_;
  // All slots, indexed as `control_bytes_`. A slot is written exactly when a tuple is stored in it, before its
  // control byte stops being empty; the slots of empty control bytes are never written and never read.
  UninitializedArray<BuildTuple> slots_;

  //______________________________________________________________________________________
  // Return the slot count for `tuple_count` tuples: the smallest multiple of `kSlotsPerGroup` with a power-of-two
  // group count, at least two groups, of which the tuples use at most 7/8. At least two groups keep
  // `group_shift_` below 64, so that `get_home_group_index` never shifts by the width of the hash.
  // Requires: `tuple_count <= 14 * 2^32`, so that the group count is at most `2^32`.
  [[nodiscard]] static std::size_t slot_count_for(std::size_t tuple_count);

  //______________________________________________________________________________________
  // Return the index of the home group of `hash` (its H1): its `64 - group_shift_` highest bits.
  [[nodiscard]] std::size_t get_home_group_index(KeyHash hash) const { return hash.bits >> group_shift_; }

  //______________________________________________________________________________________
  // Return the H2 of `hash`: bits 25 to 31, disjoint from every home group index as long as `group_shift_ >= 32`
  // keeps H1 inside the upper 32 bits.
  [[nodiscard]] static H2Tag get_h2_tag(KeyHash hash) {
    // Truncating to 32 bits first leaves exactly 7 bits behind the shift, so no mask follows.
    const H2Tag tag{static_cast<std::uint8_t>(static_cast<std::uint32_t>(hash.bits) >> kH2Shift)};
    assert(tag.bits < kEmptyControlByte && "get_h2_tag() produced a value that an empty slot also carries.");
    return tag;
  }

  //______________________________________________________________________________________
  // Return the number of groups: one group per `kSlotsPerGroup` control bytes.
  // Requires: the table is not moved-from (a moved-from table may only be destroyed or assigned to).
  [[nodiscard]] std::size_t count_groups() const { return control_bytes_.get_elements().size() / kSlotsPerGroup; }

  //______________________________________________________________________________________
  // Return the number of slots: one slot per control byte.
  // Requires: the table is not moved-from, as above.
  [[nodiscard]] std::size_t count_slots() const { return control_bytes_.get_elements().size(); }

  //______________________________________________________________________________________
  // Load the 16 control bytes of the group of `control_bytes` with index `group_index` as one SSE2 vector, so
  // that `match_byte_in_group` can compare all of them with one wanted byte.
  // Requires: `group_index` is a group of `control_bytes`, whose size is a multiple of `kSlotsPerGroup`. The
  // load then covers bytes `group_index * 16` to `group_index * 16 + 15`, inside the array also for the last
  // group; group indices are always masked to the group count before they reach this load.
  [[nodiscard]] static __m128i load_control_group(std::span<const std::uint8_t> control_bytes,
                                                  std::size_t group_index) {
    assert((control_bytes.size() % kSlotsPerGroup == 0 && group_index < control_bytes.size() / kSlotsPerGroup) &&
           "load_control_group() got a group index behind the last group of the control byte array.");
    // Boundary to the SSE2 intrinsics: `_mm_loadu_si128` dictates a vector pointer, so the address of the first
    // control byte of the group is converted here and the raw pointer travels no further.
    const std::span<const std::uint8_t> group_control_bytes =
        control_bytes.subspan(group_index * kSlotsPerGroup, kSlotsPerGroup);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the intrinsic dictates the pointer type.
    return _mm_loadu_si128(reinterpret_cast<const __m128i*>(group_control_bytes.data()));
  }

  //______________________________________________________________________________________
  // Return the mask of bytes of `control_group` that equal `wanted_byte`: bit `i` is set exactly for slot `i`
  // of the group.
  [[nodiscard]] static std::uint32_t match_byte_in_group(__m128i control_group, std::uint8_t wanted_byte) {
    // `bit_cast` gives the byte its exact bit pattern as the signed `char` that `_mm_set1_epi8` dictates.
    const __m128i wanted_bytes = _mm_set1_epi8(std::bit_cast<char>(wanted_byte));
    const int byte_matches = _mm_movemask_epi8(_mm_cmpeq_epi8(control_group, wanted_bytes));
    return static_cast<std::uint32_t>(byte_matches);
  }

  //______________________________________________________________________________________
  // Store `tuple` in the first empty slot of its group sequence, so that a probe for its key finds the tuple
  // before the first group with an empty byte.
  // Requires: at least one slot is empty before and at least one more insertion fits under the 7/8 load bound,
  // which the sizing in the constructor establishes for every build tuple.
  void insert(const BuildTuple& tuple);

  //______________________________________________________________________________________
  // Call `on_match` with the payload of every tuple stored under `key`, so that every query reuses one probe.
  // Requires: the table is not moved-from, as above.
  template <typename OnMatch>
  void for_each_match(JoinKey key, OnMatch on_match) const {
    const std::span<const std::uint8_t> control_bytes = control_bytes_.get_elements();
    const std::span<const BuildTuple> slots = slots_.get_elements();
    assert(control_bytes.data() != nullptr &&
           "for_each_match() was called on a moved-from table, which may only be destroyed or assigned to.");
    const KeyHash hash = compute_key_hash(key);
    // The group index that follows the last one is the first one, via this mask (group count minus one).
    const std::size_t group_mask = count_groups() - 1;
    std::size_t group_index = get_home_group_index(hash);
    // Invariant: every group visited so far was completely full, so a duplicate of `key` may still follow. The
    // next group is `next_stride` groups ahead, which produces the triangular offsets 0, 1, 3, 6 and so on; at
    // a power-of-two group count that sequence visits every group once, so the loop reaches a group with an
    // empty byte within `count_groups()` iterations.
    std::size_t next_stride = 1;
    bool visited_group_has_empty_byte = false;
    while (!visited_group_has_empty_byte) {
      const __m128i control_group = load_control_group(control_bytes, group_index);
      // Bit `i` of `candidate_mask` marks slot `i` of the group as carrying the H2 of `key`; clearing the
      // lowest set bit after each check walks exactly those slots, in slot order.
      std::uint32_t candidate_mask = match_byte_in_group(control_group, get_h2_tag(hash).bits);
      while (candidate_mask != 0) {
        const std::size_t slot_index =
            (group_index * kSlotsPerGroup) + static_cast<std::size_t>(std::countr_zero(candidate_mask));
        // Only candidates read their tuple: about one occupied slot in 128 shares the H2 by chance.
        if (slots[slot_index].key == key) {
          on_match(slots[slot_index].payload);
        }
        candidate_mask &= candidate_mask - 1;
      }
      // An empty byte in this group ends the probe only now, after every candidate of the group was checked:
      // had `key` a tuple in a later group, its insertion would have taken this empty slot instead.
      visited_group_has_empty_byte = match_byte_in_group(control_group, kEmptyControlByte) != 0;
      group_index = (group_index + next_stride) & group_mask;
      ++next_stride;
      assert((visited_group_has_empty_byte || next_stride <= count_groups()) &&
             "for_each_match() visited every group without an empty byte, so no slot is empty.");
    }
  }

 public:
  //______________________________________________________________________________________
  // Construct the table from all tuples of the build side with the calling thread alone.
  // The table copies the tuples; `build_tuples` may be destroyed afterward.
  // Requires: `build_tuples.size() <= 14 * 2^32`, so that the group count is at most `2^32` and H1 and H2 stay
  // disjoint.
  explicit SwissHashTable(std::span<const BuildTuple> build_tuples);

  ~SwissHashTable() = default;  // DESTRUCTOR

  // A copy would have to read the slots that no tuple was ever written to, and no caller needs one.
  SwissHashTable(const SwissHashTable&) = delete;             // COPY-CONSTRUCTOR
  SwissHashTable& operator=(const SwissHashTable&) = delete;  // COPY-ASSIGNMENT

  // A moved-from table may only be destroyed or assigned to.
  SwissHashTable(SwissHashTable&&) noexcept = default;             // MOVE-CONSTRUCTOR
  SwissHashTable& operator=(SwissHashTable&&) noexcept = default;  // MOVE-ASSIGNMENT

  //______________________________________________________________________________________
  // Return all payloads stored under `key`, in no particular order; empty if `key` was never inserted.
  [[nodiscard]] std::vector<Payload> lookup(JoinKey key) const;

  //______________________________________________________________________________________
  // Return the number of tuples stored under `key`, without allocating memory.
  [[nodiscard]] std::size_t count_matches(JoinKey key) const;

  //______________________________________________________________________________________
  // Return the number of slots, a multiple of 16 with a power-of-two group count.
  [[nodiscard]] std::size_t get_slot_count() const;
};

}  // namespace dse

#endif  // DSE_SWISS_HASH_TABLE_H
