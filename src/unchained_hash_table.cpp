#include "unchained_hash_table.h"

#include <algorithm>  // std::max
#include <bit>        // std::bit_ceil, std::countr_zero

namespace dse {

//______________________________________________________________________________________
std::size_t UnchainedHashTable::slot_count_for(std::size_t tuple_count) {
  // `1.125 * tuple_count`, rounded up, in integer arithmetic: `tuple_count + ceil(tuple_count / 8)`.
  const std::size_t scaled_tuple_count = tuple_count + ((tuple_count + 7) / 8);
  const std::size_t slot_count = std::bit_ceil(std::max(scaled_tuple_count, std::size_t{2}));

  assert(slot_count <= (std::size_t{1} << 32U) &&
         "slot_count_for() got so many tuples that the slot bits would overlap the Bloom tag bits 21 to 31.");
  return slot_count;
}

//______________________________________________________________________________________
UnchainedHashTable::UnchainedHashTable(std::span<const BuildTuple> build_tuples)
    : slot_shift_{64U - static_cast<unsigned>(std::countr_zero(slot_count_for(build_tuples.size())))},
      directory_(slot_count_for(build_tuples.size()) + 1),
      tuples_{} {
  build(build_tuples);
}

//______________________________________________________________________________________
void UnchainedHashTable::build(std::span<const BuildTuple> build_tuples) {
  assert(tuples_.empty() && "build() was called on a table that already holds tuples; the table is built once.");

  // The build is a counting sort by slot index (Figure 10, single-threaded): count the tuples per slot, turn the
  // counts into range starts with an exclusive prefix sum, then copy every tuple to the current start of its slot's
  // range and advance that start. The hash is computed twice instead of stored, which keeps the input at the 32-byte
  // tuple; the parallel build will store it next to the tuple, as the paper does.

  // Phase 1: count the tuples of every slot in the range position, and add every tuple's tag to its slot's filter.
  for (const BuildTuple& build_tuple : build_tuples) {
    const KeyHash hash = compute_key_hash(build_tuple.key);
    DirectoryEntry& slot_entry = directory_[get_slot_index(hash) + 1];
    slot_entry.increment_range_position();
    slot_entry.add_tag(kBloomTagTable.get_tag(hash));
  }

  // Phase 2: replace every count by the sum of all counts before it, which is where the slot's range starts.
  // The sentinel `directory_[0]` is skipped and keeps range position 0.
  std::size_t next_range_start = 0;  // = the number of tuples in all slots before the current one.
  for (DirectoryEntry& slot_entry : std::span<DirectoryEntry>{directory_}.subspan(1)) {
    const std::size_t slot_tuple_count = slot_entry.get_range_position();
    slot_entry.set_range_position(next_range_start);
    next_range_start += slot_tuple_count;
  }
  assert(next_range_start == build_tuples.size() && "The slot counts of build() do not add up to the tuple count.");

  // Phase 3: copy every tuple to the current start of its slot's range, then advance that start by one. Once all
  // tuples of a slot are copied, its range position has moved from the start to the end of its range, which is
  // the meaning that probes expect.
  tuples_.resize(build_tuples.size());
  for (const BuildTuple& build_tuple : build_tuples) {
    const KeyHash hash = compute_key_hash(build_tuple.key);
    DirectoryEntry& slot_entry = directory_[get_slot_index(hash) + 1];
    tuples_[slot_entry.get_range_position()] = build_tuple;
    slot_entry.increment_range_position();
  }

  assert(directory_.front().get_range_position() == 0 && "The sentinel entry must mark the start of `tuples_`.");
  assert(directory_.back().get_range_position() == tuples_.size() && "The last slot must end at the last tuple.");
}

//______________________________________________________________________________________
std::vector<Payload> UnchainedHashTable::lookup(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::vector<Payload> matching_payloads{};
  for_each_match<true>(key, [&matching_payloads](Payload payload) { matching_payloads.push_back(payload); });
  return matching_payloads;
}

//______________________________________________________________________________________
std::size_t UnchainedHashTable::count_matches(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::size_t matching_tuple_count = 0;
  for_each_match<true>(key, [&matching_tuple_count](Payload) { ++matching_tuple_count; });
  return matching_tuple_count;
}

//______________________________________________________________________________________
std::size_t UnchainedHashTable::count_matches_without_filter(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::size_t matching_tuple_count = 0;
  for_each_match<false>(key, [&matching_tuple_count](Payload) { ++matching_tuple_count; });
  return matching_tuple_count;
}

//______________________________________________________________________________________
bool UnchainedHashTable::could_contain(JoinKey key) const {
  // Nothing is assumed about the argument: every key is legal.
  const KeyHash hash = compute_key_hash(key);
  return get_slot_entry(hash).could_contain(kBloomTagTable.get_tag(hash));
}

//______________________________________________________________________________________
std::size_t UnchainedHashTable::get_slot_count() const { return count_directory_slots(); }

}  // namespace dse
