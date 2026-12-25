#include "dense_key_table.h"

#include <algorithm>  // std::max, std::min, std::ranges::fill, std::ranges::transform
#include <atomic>     // std::atomic_ref, std::memory_order_relaxed
#include <limits>     // std::numeric_limits

namespace dse {

namespace {

//______________________________________________________________________________________
// Fill `elements` with `value`; the workers of `team` share the pages, so that each page is first written by the worker
// that fills it.
template <typename Element>
void fill_in_parallel(std::span<Element> elements, Element value, WorkerTeam& team) {
  constexpr std::size_t kElementsPerJob = (std::size_t{1} << 21U) / sizeof(Element);  // One huge page.
  const std::size_t job_count = (elements.size() + kElementsPerJob - 1) / kElementsPerJob;
  team.run_jobs(job_count, [elements, value, kElementsPerJob](std::size_t /*worker_index*/, std::size_t job_index) {
    const std::size_t first_element = job_index * kElementsPerJob;
    std::ranges::fill(elements.subspan(first_element, std::min(kElementsPerJob, elements.size() - first_element)),
                      value);
  });
}

//______________________________________________________________________________________
// Add `summand` to `counter` and return the old value. Without other workers, a plain addition is enough and faster.
std::uint32_t fetch_add(std::uint32_t& counter, std::uint32_t summand, bool has_other_workers) {
  if (has_other_workers) {
    return std::atomic_ref{counter}.fetch_add(summand, std::memory_order_relaxed);
  }
  const std::uint32_t old_value = counter;
  counter += summand;
  return old_value;
}

//______________________________________________________________________________________
// Call `on_run(tuples)` for every longest run of neighbouring tuples with equal keys in `tuple_block`. Tuples with a
// frequent key then cause one access to a shared counter per run instead of one per tuple.
template <typename Tuple, typename OnRun>
void visit_runs(std::span<const Tuple> tuple_block, OnRun on_run) {
  while (!tuple_block.empty()) {
    std::size_t run_length = 1;
    while (run_length < tuple_block.size() && tuple_block[run_length].key == tuple_block.front().key) {
      ++run_length;
    }
    on_run(tuple_block.first(run_length));
    tuple_block = tuple_block.subspan(run_length);
  }
}

}  // namespace

//______________________________________________________________________________________
KeyRange::KeyRange(std::span<const JoinKey> keys)
    : smallest_key_{std::numeric_limits<std::int64_t>::max()}, largest_key_{std::numeric_limits<std::int64_t>::min()} {
  assert(!keys.empty() && "A range needs at least one key.");
  for (const JoinKey key : keys) {
    smallest_key_ = std::min(smallest_key_, static_cast<std::int64_t>(key.bits));
    largest_key_ = std::max(largest_key_, static_cast<std::int64_t>(key.bits));
  }
}

//______________________________________________________________________________________
template <typename BuildTupleType>
bool BasicDenseKeyTable<BuildTupleType>::is_suited_for(const KeyRange& key_range, std::size_t tuple_count) {
  constexpr std::uint64_t kPossibleKeysPerTuple = 128;           // Evidence: research/experiments/073-dense-limit/.
  constexpr std::uint64_t kSmallSpan = std::uint64_t{1} << 18U;  // A bitmap of 64 KiB is always acceptable.
  if (tuple_count >= std::numeric_limits<std::uint32_t>::max()) {
    return false;
  }
  return key_range.get_span() < std::max(kSmallSpan, kPossibleKeysPerTuple * tuple_count);
}

//______________________________________________________________________________________
template <typename BuildTupleType>
BasicDenseKeyTable<BuildTupleType>::BasicDenseKeyTable(std::span<const std::vector<Tuple>> tuple_blocks,
                                                       std::size_t tuple_count, KeyRange key_range, WorkerTeam& team)
    : key_range_{key_range},
      // The offsets go from 0 to the span, and one more offset stands for all keys outside of the range.
      blocks_{((key_range.get_span() + 1) / kKeysPerBlock) + 1},
      values_{tuple_count} {
  assert(is_suited_for(key_range, tuple_count) &&
         "BasicDenseKeyTable got a key range that is too large for its tuples.");
  mark_present_keys(tuple_blocks, team);
  count_smaller_keys();
  assert(distinct_key_count_ <= tuple_count && "The build side cannot have more different keys than tuples.");
  if (distinct_key_count_ == tuple_count) {
    place_unique_values(tuple_blocks, team);
  } else {
    place_grouped_values(tuple_blocks, team);
  }
}

//______________________________________________________________________________________
template <typename BuildTupleType>
void BasicDenseKeyTable<BuildTupleType>::mark_present_keys(std::span<const std::vector<Tuple>> tuple_blocks,
                                                           WorkerTeam& team) {
  const std::span<KeyBlock> blocks = blocks_.get_elements();
  fill_in_parallel(blocks, KeyBlock{}, team);
  const bool has_other_workers = team.get_worker_count() > 1;
  team.run_jobs(tuple_blocks.size(), [&](std::size_t /*worker_index*/, std::size_t block_index) {
    for (const Tuple& tuple : tuple_blocks[block_index]) {
      const std::uint64_t key_offset = key_range_.get_offset(tuple.key);
      assert(key_offset <= key_range_.get_span() && "Every build key must lie in the key range.");
      std::uint32_t& present_keys = blocks[key_offset / kKeysPerBlock].present_keys;
      const std::uint32_t key_bit = std::uint32_t{1} << (key_offset % kKeysPerBlock);
      if (!has_other_workers) {
        present_keys |= key_bit;
      } else if ((std::atomic_ref{present_keys}.load(std::memory_order_relaxed) & key_bit) == 0) {
        // The test before keeps the cache line shared if many tuples have the same key.
        std::atomic_ref{present_keys}.fetch_or(key_bit, std::memory_order_relaxed);
      }
    }
  });
}

//______________________________________________________________________________________
template <typename BuildTupleType>
void BasicDenseKeyTable<BuildTupleType>::count_smaller_keys() {
  std::uint32_t smaller_key_count = 0;
  for (KeyBlock& block : blocks_.get_elements()) {
    block.smaller_key_count = smaller_key_count;
    smaller_key_count += static_cast<std::uint32_t>(std::popcount(block.present_keys));
  }
  distinct_key_count_ = smaller_key_count;
}

//______________________________________________________________________________________
template <typename BuildTupleType>
void BasicDenseKeyTable<BuildTupleType>::place_unique_values(std::span<const std::vector<Tuple>> tuple_blocks,
                                                             WorkerTeam& team) {
  const std::span<Values> values = values_.get_elements();
  team.run_jobs(tuple_blocks.size(), [&](std::size_t /*worker_index*/, std::size_t block_index) {
    // No two tuples have the same rank, so the workers write to different places.
    for (const Tuple& tuple : tuple_blocks[block_index]) {
      values[get_rank_of_build_key(tuple.key)] = collect_values(tuple);
    }
  });
}

//______________________________________________________________________________________
template <typename BuildTupleType>
void BasicDenseKeyTable<BuildTupleType>::place_grouped_values(std::span<const std::vector<Tuple>> tuple_blocks,
                                                              WorkerTeam& team) {
  // This is a counting sort by rank. `next_positions[r]` first counts the tuples of rank `r`, then holds the start of
  // their range, and after the last phase its end, which is the meaning of `range_ends_[r + 1]`.
  const std::span<std::uint32_t> range_ends = range_ends_.emplace(distinct_key_count_ + 1).get_elements();
  fill_in_parallel(range_ends, std::uint32_t{0}, team);
  const std::span<std::uint32_t> next_positions = range_ends.subspan(1);
  const bool has_other_workers = team.get_worker_count() > 1;
  team.run_jobs(tuple_blocks.size(), [&](std::size_t /*worker_index*/, std::size_t block_index) {
    visit_runs(std::span<const Tuple>{tuple_blocks[block_index]}, [&](std::span<const Tuple> run) {
      fetch_add(next_positions[get_rank_of_build_key(run.front().key)], static_cast<std::uint32_t>(run.size()),
                has_other_workers);
    });
  });

  std::uint32_t next_range_start = 0;
  for (std::uint32_t& next_position : next_positions) {
    const std::uint32_t rank_tuple_count = next_position;
    next_position = next_range_start;
    next_range_start += rank_tuple_count;
  }
  assert(next_range_start == values_.get_elements().size() && "Every build tuple must belong to one rank.");

  const std::span<Values> values = values_.get_elements();
  team.run_jobs(tuple_blocks.size(), [&](std::size_t /*worker_index*/, std::size_t block_index) {
    visit_runs(std::span<const Tuple>{tuple_blocks[block_index]}, [&](std::span<const Tuple> run) {
      const std::uint32_t first_position = fetch_add(next_positions[get_rank_of_build_key(run.front().key)],
                                                     static_cast<std::uint32_t>(run.size()), has_other_workers);
      std::ranges::transform(run, values.subspan(first_position, run.size()).begin(),
                             [](const Tuple& tuple) { return collect_values(tuple); });
    });
  });
}

// The tables are compiled here for the tuple sizes in use.
template class BasicDenseKeyTable<SizedBuildTuple<16>>;
template class BasicDenseKeyTable<SizedBuildTuple<32>>;

}  // namespace dse
