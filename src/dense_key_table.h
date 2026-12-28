#ifndef DSE_DENSE_KEY_TABLE_H
#define DSE_DENSE_KEY_TABLE_H

#include <algorithm>  // std::max, std::min, std::ranges::all_of
#include <array>      // std::array
#include <bit>        // std::popcount
#include <cassert>    // assert
#include <cstddef>    // std::size_t
#include <cstdint>    // std::int64_t, std::uint32_t, std::uint64_t
#include <limits>     // std::numeric_limits
#include <optional>   // std::nullopt, std::optional
#include <ranges>     // std::views::iota, std::views::stride, std::views::zip
#include <span>       // std::span
#include <tuple>      // std::tuple_size_v

#include "join_tuple.h"           // dse::JoinKey, dse::ProbeTuple, dse::SizedBuildTuple, dse::collect_values
#include "uninitialized_array.h"  // dse::UninitializedArray
#include "worker_team.h"          // dse::WorkerTeam

namespace dse {

// Represents the smallest and the largest key of a build side. The keys are compared as signed numbers, so that a
// column with small positive and negative values has a small range.
class KeyRange {
 private:
  std::int64_t smallest_key_;  // The smallest key.
  std::int64_t largest_key_;   // The largest key; not smaller than `smallest_key_`.

 public:
  //______________________________________________________________________________________
  // Construct the range of `keys`. Requires: `keys` is not empty.
  explicit KeyRange(std::span<const JoinKey> keys);

  //______________________________________________________________________________________
  // Extend the range by the keys of `other`.
  void extend_by(const KeyRange& other) {
    smallest_key_ = std::min(smallest_key_, other.smallest_key_);
    largest_key_ = std::max(largest_key_, other.largest_key_);
  }

  //______________________________________________________________________________________
  // Return the number below the smallest key. Below the smallest number of all, the subtraction wraps around to the
  // largest. The result is outside of the range unless the range holds every number of 64 bits.
  [[nodiscard]] JoinKey get_key_below() const { return JoinKey{static_cast<std::uint64_t>(smallest_key_) - 1}; }

  //______________________________________________________________________________________
  // Return a key outside of the range, or nothing if the range holds every number of 64 bits.
  [[nodiscard]] std::optional<JoinKey> find_absent_key() const {
    return get_span() == std::numeric_limits<std::uint64_t>::max() ? std::nullopt : std::optional{get_key_below()};
  }

  //______________________________________________________________________________________
  // Return the distance of `key` from the smallest key. For a key outside of the range, it is larger than `get_span()`.
  [[nodiscard]] std::uint64_t get_offset(JoinKey key) const {
    return key.bits - static_cast<std::uint64_t>(smallest_key_);
  }

  //______________________________________________________________________________________
  // Return the distance between the smallest and the largest key.
  [[nodiscard]] std::uint64_t get_span() const {
    return static_cast<std::uint64_t>(largest_key_) - static_cast<std::uint64_t>(smallest_key_);
  }
};

//______________________________________________________________________________________________________________________
// Represents a join table for build keys from a small range, which uses the key itself as an index instead of a hash.
//
// Idea: a bitmap holds one bit per possible key between the smallest and the largest build key. Every 32 bits lie next
// to the number of set bits before them, so one load and one `popcnt` give the rank of a key among the keys that occur.
// The values of the tuples lie in an array in the order of the ranks. If keys occur more than once, a second array
// holds the range of positions of every rank, like the directory of the unchained table. The table stores no keys,
// because a rank belongs to exactly one key, and its bitmap lets no key without a match pass.
//
// Source: Barber et al., "Memory-Efficient Hash Joins", VLDB 2014 (concise array table).
// Evidence: research/experiments/067-dense-key-table/.
template <typename BuildTupleType>
class BasicDenseKeyTable {
 public:
  using Tuple = BuildTupleType;                                          // The type of the build tuples.
  using Values = decltype(collect_values(Tuple{}));                      // The payload and the carried columns.
  static constexpr std::size_t kValueCount = std::tuple_size_v<Values>;  // The number of values per tuple.

 private:
  static constexpr std::size_t kKeysPerBlock = 32;  // The number of possible keys that one block covers.
  // A prefetch costs time if the data is cached anyway, so only arrays larger than the L2 cache are prefetched.
  static constexpr std::size_t kLargestUnprefetchedBytes = std::size_t{1} << 20U;  // The L2 cache of one core.

  // Represents 32 neighbouring possible keys.
  struct KeyBlock {
    std::uint32_t present_keys{};       // Bit `i` = whether possible key `i` of the block occurs in the build side.
    std::uint32_t smaller_key_count{};  // The number of different build keys in all earlier blocks.
  };

  KeyRange key_range_;                 // The range of the build keys.
  std::size_t distinct_key_count_{0};  // The number of different build keys.

  // `blocks_[b]` covers the keys with the offsets `32 * b` to `32 * b + 31`. The offset behind the largest key belongs
  // to a block as well, and its bit is never set, so that a probe can map every key outside of the range to it.
  UninitializedArray<KeyBlock> blocks_;

  // The values of all build tuples, ordered by key.
  UninitializedArray<Values> values_;

  // `range_ends_[r + 1]` = the position in `values_` behind the last tuple of the key with rank `r`, and
  // `range_ends_[0]` = 0. Empty if every key occurs once: then the tuple of rank `r` has the position `r`.
  std::optional<UninitializedArray<std::uint32_t>> range_ends_{};

  //______________________________________________________________________________________
  // Return whether the key with offset `key_offset` occurs in the build side.
  [[nodiscard]] static bool is_present(KeyBlock block, std::uint64_t key_offset) {
    return ((block.present_keys >> (key_offset % kKeysPerBlock)) & 1U) != 0;
  }

  //______________________________________________________________________________________
  // Return the number of different build keys that are smaller than the key with offset `key_offset` in `block`.
  [[nodiscard]] static std::uint32_t compute_rank(KeyBlock block, std::uint64_t key_offset) {
    const std::uint32_t smaller_keys_of_block =
        block.present_keys & ((std::uint32_t{1} << (key_offset % kKeysPerBlock)) - 1);
    return block.smaller_key_count + static_cast<std::uint32_t>(std::popcount(smaller_keys_of_block));
  }

  //______________________________________________________________________________________
  // Return the rank of `key`. Requires: `key` occurs in the build side, and the ranks are complete.
  [[nodiscard]] std::uint32_t get_rank_of_build_key(JoinKey key) const {
    const std::uint64_t key_offset = key_range_.get_offset(key);
    const KeyBlock block = blocks_.get_elements()[key_offset / kKeysPerBlock];
    assert(is_present(block, key_offset) && "Every build key must have its bit in the bitmap.");
    return compute_rank(block, key_offset);
  }

  //______________________________________________________________________________________
  // Set the bits of all keys in `tuple_ranges`.
  void mark_present_keys(std::span<const std::span<const Tuple>> tuple_ranges, WorkerTeam& team);

  //______________________________________________________________________________________
  // Compute `smaller_key_count` of every block from the bits.
  void count_smaller_keys();

  //______________________________________________________________________________________
  // Write the values of `tuple_ranges`, whose keys are all different, to the positions of their ranks.
  void place_unique_values(std::span<const std::span<const Tuple>> tuple_ranges, WorkerTeam& team);

  //______________________________________________________________________________________
  // Compute the range of positions of every rank and write the values of `tuple_ranges` into them.
  void place_grouped_values(std::span<const std::span<const Tuple>> tuple_ranges, WorkerTeam& team);

 public:
  //______________________________________________________________________________________
  // Return whether the table suits `tuple_count` tuples with keys in `key_range`: its bitmap takes at most 32 bytes per
  // tuple or is small anyway, and all positions fit into 32 bits.
  [[nodiscard]] static bool is_suited_for(const KeyRange& key_range, std::size_t tuple_count);

  //______________________________________________________________________________________
  // Construct the table from the `tuple_count` tuples in all `tuple_ranges`, whose keys lie in `key_range`. The table
  // copies the values; the blocks may be destroyed afterward. Requires: `is_suited_for(key_range, tuple_count)`.
  BasicDenseKeyTable(std::span<const std::span<const Tuple>> tuple_ranges, std::size_t tuple_count, KeyRange key_range,
                     WorkerTeam& team);

  //______________________________________________________________________________________
  // Return a key that no build tuple has.
  [[nodiscard]] JoinKey get_absent_key() const { return key_range_.get_key_below(); }

  //______________________________________________________________________________________
  // Return whether every number between the smallest and the largest build key is a build key.
  [[nodiscard]] bool has_no_gaps() const { return distinct_key_count_ == key_range_.get_span() + 1; }

  //______________________________________________________________________________________
  // Return whether no key occurs more than once in the build side.
  [[nodiscard]] bool has_unique_keys() const { return !range_ends_.has_value(); }

  //______________________________________________________________________________________
  // Find out which of the `probe_count` keys `get_key(0)`, `get_key(1)`, ... occur in the build side, no matter how
  // often; write their indices to the start of `matched_indices`, in ascending order, and their ranks among the
  // different build keys to the same places of `matched_ranks`. Return their number. Both lists may be overwritten
  // behind the last key. Requires: both lists have at least `probe_count` elements.
  template <typename GetKey>
  std::size_t find_present_keys(std::size_t probe_count, GetKey get_key, std::span<std::uint32_t> matched_indices,
                                std::span<std::uint64_t> matched_ranks) const {
    assert((matched_indices.size() >= probe_count && matched_ranks.size() >= probe_count) &&
           "find_present_keys() needs one place per probe key in both lists.");
    // Write the index and the rank of every key that `find_rank(offset, rank)` finds, and return the number of these
    // keys.
    const auto collect_ranks = [&](auto find_rank) {
      std::size_t found_key_count = 0;
      for (const std::size_t probe_index : std::views::iota(std::size_t{0}, probe_count)) {
        matched_indices[found_key_count] = static_cast<std::uint32_t>(probe_index);
        const bool is_found = find_rank(key_range_.get_offset(get_key(probe_index)), matched_ranks[found_key_count]);
        found_key_count += static_cast<std::size_t>(is_found);
      }
      return found_key_count;
    };

    const std::uint64_t key_span = key_range_.get_span();
    if (has_no_gaps()) {
      // Optimization E074: the rank of a key is its offset, so the bitmap is not read.
      // Evidence: research/experiments/074-keys-without-gaps/.
      return collect_ranks([key_span](std::uint64_t key_offset, std::uint64_t& rank) {
        rank = key_offset;
        return key_offset <= key_span;
      });
    }
    return collect_ranks([key_span, blocks = blocks_.get_elements()](std::uint64_t key_offset, std::uint64_t& rank) {
      const std::uint64_t mapped_offset =
          std::min(key_offset, key_span + 1);  // The bit of `key_span + 1` is never set.
      const KeyBlock block = blocks[mapped_offset / kKeysPerBlock];
      rank = compute_rank(block, mapped_offset);
      return is_present(block, mapped_offset);
    });
  }

  //______________________________________________________________________________________
  // Find the match of each of the `probe_count` keys `get_key(0)`, `get_key(1)`, ...; write the indices of the keys
  // with a match to the start of `matched_indices`, in ascending order, and value `v` of the matches to the same places
  // of `matched_values[v]`. Return the number of matches. All lists may be overwritten behind the last match.
  //
  // Every key has at most one match, so no place is tested: the next index overwrites the one of a key without a match.
  // Requires: `has_unique_keys()`, and all lists have at least `probe_count` elements.
  template <typename GetKey>
  std::size_t find_unique_matches(std::size_t probe_count, GetKey get_key, std::span<std::uint32_t> matched_indices,
                                  std::array<std::span<std::uint64_t>, kValueCount> matched_values) const {
    assert(has_unique_keys() && "find_unique_matches() would lose matches of a key that occurs more than once.");
    assert((matched_indices.size() >= probe_count &&
            std::ranges::all_of(matched_values, [=](auto list) { return list.size() >= probe_count; })) &&
           "find_unique_matches() needs one place per probe key in every list.");
    const std::span<std::uint64_t> matched_ranks = matched_values.front();  // The loop below replaces the ranks.
    const std::size_t match_count = find_present_keys(probe_count, get_key, matched_indices, matched_ranks);
    const std::span<const Values> values = values_.get_elements();
    for (const std::size_t match_index : std::views::iota(std::size_t{0}, match_count)) {
      const Values& match_values = values[matched_ranks[match_index]];
      for (const auto& [value_list, value] : std::views::zip(matched_values, match_values)) {
        value_list[match_index] = value;
      }
    }
    return match_count;
  }

  //______________________________________________________________________________________
  // Call `on_match(probe_tuple, build_values)` for every pair of a tuple in `probe_tuples` and a build tuple with the
  // same key, in the order of `probe_tuples`.
  //
  // The probe runs in stages over blocks of tuples, so that the accesses of one stage overlap in time: look up the bits
  // of all keys and keep the ones that are present, without a branch; then read the values.
  template <typename OnMatch>
  void for_each_match_batched(std::span<const ProbeTuple> probe_tuples, OnMatch on_match) const {
    constexpr std::size_t kStepSize = 256;
    // Represents a probe tuple whose key occurs in the build side.
    struct Candidate {
      std::uint32_t probe_index{};  // The position of the tuple in the current step.
      std::uint32_t key_rank{};     // The rank of its key.
    };
    std::array<Candidate, kStepSize> candidates;  // NOLINT(cppcoreguidelines-pro-type-member-init): written before use.
    const std::span<const KeyBlock> blocks = blocks_.get_elements();
    const std::span<const Values> values = values_.get_elements();
    const std::uint64_t absent_offset = key_range_.get_span() + 1;  // The offset whose bit is never set.
    for (const std::size_t step_start :
         std::views::iota(std::size_t{0}, probe_tuples.size()) | std::views::stride(kStepSize)) {
      const std::span<const ProbeTuple> step_tuples =
          probe_tuples.subspan(step_start, std::min(kStepSize, probe_tuples.size() - step_start));
      std::size_t candidate_count = 0;
      for (const std::size_t probe_index : std::views::iota(std::size_t{0}, step_tuples.size())) {
        const std::uint64_t key_offset = std::min(key_range_.get_offset(step_tuples[probe_index].key), absent_offset);
        const KeyBlock block = blocks[key_offset / kKeysPerBlock];
        candidates[candidate_count] = Candidate{.probe_index = static_cast<std::uint32_t>(probe_index),
                                                .key_rank = compute_rank(block, key_offset)};
        candidate_count += static_cast<std::size_t>(is_present(block, key_offset));
      }
      const std::span<const Candidate> step_candidates = std::span{candidates}.first(candidate_count);
      if (!range_ends_.has_value()) {
        for (const Candidate& candidate : step_candidates) {
          on_match(step_tuples[candidate.probe_index], values[candidate.key_rank]);
        }
        continue;
      }
      const std::span<const std::uint32_t> range_ends = range_ends_->get_elements();
      for (const Candidate& candidate : step_candidates) {
        __builtin_prefetch(&range_ends[candidate.key_rank]);
      }
      for (const Candidate& candidate : step_candidates) {
        __builtin_prefetch(&values[range_ends[candidate.key_rank]]);
      }
      // Optimization E109: the last value of a run often lies in the next cache line. Every rank has at least one
      // tuple, so the position before its end lies in its run. Evidence: research/experiments/109-dense-prefetch/.
      if (values.size_bytes() > kLargestUnprefetchedBytes) {
        for (const Candidate& candidate : step_candidates) {
          __builtin_prefetch(&values[range_ends[candidate.key_rank + 1] - 1]);
        }
      }
      for (const Candidate& candidate : step_candidates) {
        const std::size_t first_position = range_ends[candidate.key_rank];
        const std::size_t end_position = range_ends[candidate.key_rank + 1];
        for (const Values& build_values : values.subspan(first_position, end_position - first_position)) {
          on_match(step_tuples[candidate.probe_index], build_values);
        }
      }
    }
  }
};

// The table for tuples with one value.
using DenseKeyTable = BasicDenseKeyTable<SizedBuildTuple<16>>;

}  // namespace dse

#endif  // DSE_DENSE_KEY_TABLE_H
