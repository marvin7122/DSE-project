#ifndef DSE_ROBIN_HOOD_HASH_TABLE_H
#define DSE_ROBIN_HOOD_HASH_TABLE_H

#include <cstddef>  // std::size_t
#include <span>     // std::span
#include <vector>   // std::vector

#include "join_tuple.h"           // dse::BuildTuple, dse::JoinKey, dse::Payload
#include "key_hash.h"             // dse::KeyHash, dse::compute_key_hash
#include "uninitialized_array.h"  // dse::UninitializedArray

namespace dse {

// Represents a hash table with open addressing and Robin Hood insertion: a join hash table that is built once from all
// build tuples and then only probed. It is the second competitor of the paper (Birler et al., Section 4, Figure 16).
//
// Idea: all tuples lie in one array of slots. A tuple belongs into its home slot, which its hash selects; if that slot
// is taken, the tuple moves on to the next slots (linear probing). An insertion that meets a tuple closer to its home
// slot than the inserted one takes that slot and moves the other tuple on (Celis, Larson, Munro: "Robin Hood Hashing",
// 1985). Along the slots, the distance from home therefore never drops below what a stored key would need, so a probe
// for an absent key stops at the first tuple that is closer to its home slot than the probe is.
//
// Duplicates are stored inline: `d` tuples of one key occupy `d` slots and push the tuples behind them away from their
// home slots. Building with `d` duplicates of one key takes `O(d^2)` steps, because each of them passes the earlier
// ones.
//
// The paper does not describe its Robin Hood table. The load factor, the stored probe length and the missing Bloom
// filter are choices of this project (research/experiments/013-robin-hood-table).
class RobinHoodHashTable {
 private:
  // Represents one slot: empty, or a build tuple with its probe length. 40 bytes, as much as a `ChainEntry` of
  // `ChainedHashTable`.
  struct Slot {
    BuildTuple tuple{};          // The stored tuple; meaningless if the slot is empty.
    std::size_t probe_length{};  // The number of slots from the home slot to this one, both included; 0 = empty.
  };

  // The number of high hash bits that are shifted out to obtain the home slot: `64 - log2(slot count)`.
  unsigned slot_shift_;
  // All slots, indexed by the slot index. The size is a power of two, at least 2, and at least one slot is empty, so
  // that every walk over the slots ends.
  UninitializedArray<Slot> slots_;

  //______________________________________________________________________________________
  // Return the slot count for `tuple_count` tuples: the smallest power of two, at least 2, of which the tuples use at
  // most 75 %.
  [[nodiscard]] static std::size_t slot_count_for(std::size_t tuple_count);

  //______________________________________________________________________________________
  // Return the index of the home slot of `hash`: its `64 - slot_shift_` highest bits.
  [[nodiscard]] std::size_t get_home_index(KeyHash hash) const { return hash.bits >> slot_shift_; }

  //______________________________________________________________________________________
  // Return the index of the slot behind `slot_index`; the first slot follows the last one.
  [[nodiscard]] std::size_t get_next_index(std::size_t slot_index) const {
    return (slot_index + 1) & (slots_.get_elements().size() - 1);
  }

  //______________________________________________________________________________________
  // Store `tuple`, and move every tuple that loses its slot to a later one.
  // Requires: at least two slots are empty, so that one stays empty.
  void insert(const BuildTuple& tuple);

  //______________________________________________________________________________________
  // Call `on_match` with the payload of every tuple stored under `key`, by walking the probe sequence of `key`.
  // Named apart from the public `for_each_match`, whose signature is the same, so that the public function can
  // forward to this probe instead of redeclaring it.
  template <typename OnMatch>
  void visit_matches_in_probe_sequence(JoinKey key, OnMatch on_match) const {
    const std::span<const Slot> slots = slots_.get_elements();
    std::size_t slot_index = get_home_index(compute_key_hash(key));
    // `probe_length` = the probe length that a tuple with `key` would have in slot `slot_index`. A slot with a smaller
    // one, which includes every empty slot, proves that no tuple with `key` follows.
    std::size_t probe_length = 1;
    while (slots[slot_index].probe_length >= probe_length) {
      if (slots[slot_index].tuple.key == key) {
        on_match(slots[slot_index].tuple.payload);
      }
      slot_index = get_next_index(slot_index);
      ++probe_length;
    }
  }

 public:
  //______________________________________________________________________________________
  // Construct the table from all tuples of the build side with the calling thread alone.
  // The table copies the tuples; `build_tuples` may be destroyed afterward.
  explicit RobinHoodHashTable(std::span<const BuildTuple> build_tuples);

  //______________________________________________________________________________________
  // Call `on_match` with the payload of every tuple whose key equals `key`, in probe-sequence order, so that a
  // query operator can materialize matches inside the probe instead of allocating one vector per probe key
  // through `lookup`. Defined here, next to the private probe, so that a caller with a probe loop can inline
  // the probe.
  template <typename OnMatch>
  void for_each_match(JoinKey key, OnMatch on_match) const {
    // Nothing is assumed about the arguments: every key is legal, and `on_match` is only called.
    visit_matches_in_probe_sequence(key, on_match);
  }

  //______________________________________________________________________________________
  // Return all payloads stored under `key`, in no particular order; empty if `key` was never inserted.
  [[nodiscard]] std::vector<Payload> lookup(JoinKey key) const;

  //______________________________________________________________________________________
  // Return the number of tuples stored under `key`, without allocating memory.
  [[nodiscard]] std::size_t count_matches(JoinKey key) const;
};

}  // namespace dse

#endif  // DSE_ROBIN_HOOD_HASH_TABLE_H
