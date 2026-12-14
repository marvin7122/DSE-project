#include "robin_hood_hash_table.h"

#include <algorithm>  // std::max, std::ranges::fill
#include <bit>        // std::bit_ceil, std::countr_zero
#include <cassert>    // assert
#include <utility>    // std::swap

namespace dse {

//______________________________________________________________________________________
std::size_t RobinHoodHashTable::slot_count_for(std::size_t tuple_count) {
  // `tuple_count / 0.75`, rounded up, in integer arithmetic: `tuple_count + ceil(tuple_count / 3)`.
  const std::size_t slot_count = std::bit_ceil(std::max(tuple_count + ((tuple_count + 2) / 3), std::size_t{2}));
  assert(slot_count > tuple_count && "slot_count_for() must leave at least one slot empty, or a probe never ends.");
  return slot_count;
}

//______________________________________________________________________________________
void RobinHoodHashTable::insert(const BuildTuple& tuple) {
  const std::span<Slot> slots = slots_.get_elements();
  std::size_t slot_index = get_home_index(compute_key_hash(tuple.key));
  // The tuple that still needs a slot, with the probe length that it would have in slot `slot_index`.
  Slot homeless_slot{.tuple = tuple, .probe_length = 1};

  while (slots[slot_index].probe_length != 0) {
    // The stored tuple is closer to its home slot, so it gives up its slot and moves on instead.
    if (slots[slot_index].probe_length < homeless_slot.probe_length) {
      std::swap(slots[slot_index], homeless_slot);
    }
    slot_index = get_next_index(slot_index);
    ++homeless_slot.probe_length;
    assert(homeless_slot.probe_length <= slots.size() && "insert() found no empty slot in the whole table.");
  }
  slots[slot_index] = homeless_slot;
}

//______________________________________________________________________________________
RobinHoodHashTable::RobinHoodHashTable(std::span<const BuildTuple> build_tuples)
    : slot_shift_{64U - static_cast<unsigned>(std::countr_zero(slot_count_for(build_tuples.size())))},
      slots_(slot_count_for(build_tuples.size())) {
  std::ranges::fill(slots_.get_elements(), Slot{});
  for (const BuildTuple& build_tuple : build_tuples) {
    insert(build_tuple);
  }
}

//______________________________________________________________________________________
std::vector<Payload> RobinHoodHashTable::lookup(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::vector<Payload> matching_payloads{};
  for_each_match(key, [&matching_payloads](Payload payload) { matching_payloads.push_back(payload); });
  return matching_payloads;
}

//______________________________________________________________________________________
std::size_t RobinHoodHashTable::count_matches(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::size_t matching_tuple_count = 0;
  for_each_match(key, [&matching_tuple_count](Payload) { ++matching_tuple_count; });
  return matching_tuple_count;
}

}  // namespace dse
