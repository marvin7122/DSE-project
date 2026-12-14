#include "unchained_hash_table.h"

#include <algorithm>  // std::max, std::ranges::fill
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
      tuples_{build_tuples.size()} {
  std::ranges::fill(directory_.get_elements(), DirectoryEntry{});
  build(build_tuples);
}

//______________________________________________________________________________________
void UnchainedHashTable::build(std::span<const BuildTuple> build_tuples) {
  const std::span<DirectoryEntry> directory = directory_.get_elements();
  const std::span<BuildTuple> all_tuples = tuples_.get_elements();
  assert(all_tuples.size() == build_tuples.size() && "build() needs one storage element per build tuple.");

  // The build is a counting sort by slot index (Figure 10, single-threaded): count the tuples per slot, turn the
  // counts into range starts with an exclusive prefix sum, then copy every tuple to the current start of its slot's
  // range and advance that start. The hash is computed twice instead of stored, which keeps the input at the 32-byte
  // tuple; the parallel build will store it next to the tuple, as the paper does.

  // Phase 1: count the bytes of every slot's tuples in the upper bits of its entry, and add every tuple's tag to its
  // slot's filter.
  for (const BuildTuple& build_tuple : build_tuples) {
    const KeyHash hash = compute_key_hash(build_tuple.key);
    DirectoryEntry& slot_entry = directory[get_slot_index(hash) + 1];
    slot_entry.count_tuple(kBloomTagTable.get_tag(hash));
  }

  // Phase 2: replace every byte count by the address where the slot's range starts, which is the start of the tuple
  // array plus all byte counts before the slot. The sentinel `directory_[0]` receives the start of the array.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the directory layout stores addresses as integers.
  const auto tuple_array_address = reinterpret_cast<std::uint64_t>(all_tuples.data());
  directory.front().set_tuple_address(tuple_array_address);
  std::uint64_t next_range_address = tuple_array_address;
  for (DirectoryEntry& slot_entry : directory.subspan(1)) {
    const std::uint64_t slot_byte_count = slot_entry.get_counted_byte_count();
    slot_entry.set_tuple_address(next_range_address);
    next_range_address += slot_byte_count;
  }
  assert(next_range_address - tuple_array_address == build_tuples.size_bytes() &&
         "The slot byte counts of build() do not add up to the size of the build side.");

  // Phase 3: copy every tuple to the current start of its slot's range, then advance that start by one. Once all
  // tuples of a slot are copied, its address has moved from the start to the end of its range, which is
  // the meaning that probes expect.
  for (const BuildTuple& build_tuple : build_tuples) {
    const KeyHash hash = compute_key_hash(build_tuple.key);
    DirectoryEntry& slot_entry = directory[get_slot_index(hash) + 1];
    *slot_entry.get_tuple_address() = build_tuple;
    slot_entry.advance_past_tuple();
  }

  assert(directory.front().get_tuple_address() == all_tuples.data() &&
         "The sentinel entry must mark the start of `tuples_`.");
  assert(directory.back().get_tuple_address() == std::to_address(all_tuples.end()) &&
         "The last slot must end at the last tuple.");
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
