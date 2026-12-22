#include "swiss_hash_table.h"

#include <algorithm>  // std::max, std::ranges::fill
#include <bit>        // std::bit_ceil, std::countr_zero, std::has_single_bit
#include <cassert>    // assert

namespace dse {

//______________________________________________________________________________________
std::size_t SwissHashTable::slot_count_for(std::size_t tuple_count) {
  // One group carries at most `16 * 7/8 = 14` tuples under the load bound.
  constexpr std::size_t kTuplesPerGroupAtLoadBound = kSlotsPerGroup * 7 / 8;
  [[maybe_unused]] constexpr std::size_t kMaxGroupCount = std::size_t{1} << 32U;
  assert(tuple_count <= kTuplesPerGroupAtLoadBound * kMaxGroupCount &&
         "slot_count_for() got more tuples than 2^32 groups carry, so H1 would overlap the H2 bits 25 to 31.");
  // `tuple_count / 14`, rounded up, in integer arithmetic; the minimum of 2 groups keeps `group_shift_` below 64.
  const std::size_t group_count = std::bit_ceil(
      std::max((tuple_count + kTuplesPerGroupAtLoadBound - 1) / kTuplesPerGroupAtLoadBound, std::size_t{2}));
  const std::size_t slot_count = group_count * kSlotsPerGroup;
  assert((std::has_single_bit(group_count) && tuple_count <= slot_count / 8 * 7 && slot_count > tuple_count) &&
         "slot_count_for() must leave at least one slot empty at load at most 7/8, or a probe never ends.");
  return slot_count;
}

//______________________________________________________________________________________
void SwissHashTable::insert(const BuildTuple& tuple) {
  const std::span<std::uint8_t> control_bytes = control_bytes_.get_elements();
  const std::span<BuildTuple> slots = slots_.get_elements();
  const KeyHash hash = compute_key_hash(tuple.key);
  const std::size_t group_mask = count_groups() - 1;  // The first group follows the last one, via this mask.
  std::size_t group_index = get_home_group_index(hash);
  // Invariant: every group visited so far was completely full, as in `for_each_match`.
  std::size_t next_stride = 1;
  bool tuple_is_stored = false;
  while (!tuple_is_stored) {
    const std::uint32_t empty_mask =
        match_byte_in_group(load_control_group(control_bytes, group_index), kEmptyControlByte);
    if (empty_mask != 0) {
      // The lowest set bit names the first empty slot of the group.
      const std::size_t slot_index =
          (group_index * kSlotsPerGroup) + static_cast<std::size_t>(std::countr_zero(empty_mask));
      // The tuple is written before its control byte stops being empty, so a control byte that is not empty
      // always names a written slot (nobody probes during the build, but the invariant then needs no phase).
      slots[slot_index] = tuple;
      control_bytes[slot_index] = get_h2_tag(hash).bits;
      tuple_is_stored = true;
    }
    group_index = (group_index + next_stride) & group_mask;
    ++next_stride;
    assert((tuple_is_stored || next_stride <= count_groups()) &&
           "insert() visited every group without an empty slot, so the table holds more tuples than its sizing.");
  }
}

//______________________________________________________________________________________
SwissHashTable::SwissHashTable(std::span<const BuildTuple> build_tuples)
    : group_shift_{64U - static_cast<unsigned>(std::countr_zero(slot_count_for(build_tuples.size()) / kSlotsPerGroup))},
      control_bytes_(slot_count_for(build_tuples.size())),
      slots_(slot_count_for(build_tuples.size())) {
  assert(group_shift_ >= 32U && "The Swiss table has more than 2^32 groups, so H1 overlaps the H2 bits 25 to 31.");
  // Every slot starts empty. The slot array stays uninitialized: `for_each_match` reads a slot only where the
  // control byte carries the H2 of the probe key, and such a slot was written by `insert`.
  std::ranges::fill(control_bytes_.get_elements(), kEmptyControlByte);
  for (const BuildTuple& build_tuple : build_tuples) {
    insert(build_tuple);
  }
}

//______________________________________________________________________________________
std::vector<Payload> SwissHashTable::lookup(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::vector<Payload> matching_payloads{};
  for_each_match(key, [&matching_payloads](Payload payload) { matching_payloads.push_back(payload); });
  return matching_payloads;
}

//______________________________________________________________________________________
std::size_t SwissHashTable::count_matches(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::size_t matching_tuple_count = 0;
  for_each_match(key, [&matching_tuple_count](Payload) { ++matching_tuple_count; });
  return matching_tuple_count;
}

//______________________________________________________________________________________
std::size_t SwissHashTable::get_slot_count() const {
  // Nothing is assumed about the table beyond what `count_slots` requires.
  return count_slots();
}

}  // namespace dse
