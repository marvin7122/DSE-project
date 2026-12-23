#include "unchained_hash_table.h"

#include <algorithm>  // std::max, std::ranges::fill
#include <bit>        // std::bit_ceil, std::countr_zero, std::has_single_bit
#include <cstddef>    // std::byte, std::size_t
#include <numeric>    // std::exclusive_scan
#include <ranges>     // std::views::stride
#include <span>       // std::span, std::as_bytes

namespace dse {

namespace {

//______________________________________________________________________________________
// Ask the processor to load the cache lines of `bytes` for writing. Does nothing if `bytes` is too large for the L2
// cache, because the first lines would be evicted again before they are used.
void prefetch_for_writing(std::span<const std::byte> bytes) {
  constexpr std::size_t kLargestPrefetchedByteCount = std::size_t{1} << 19U;  // Half of the L2 cache of Zen 4.
  constexpr std::size_t kCacheLineBytes = 64;
  if (bytes.size() > kLargestPrefetchedByteCount) {
    return;
  }
  for (const std::byte& first_byte_of_line : bytes | std::views::stride(kCacheLineBytes)) {
    constexpr int kForWriting = 1;
    constexpr int kIntoAllCacheLevels = 3;
    __builtin_prefetch(&first_byte_of_line, kForWriting, kIntoAllCacheLevels);
  }
}

}  // namespace

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
std::size_t BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::slot_count_for(
    std::size_t tuple_count, PartitionCount partition_count) {
  // `1.125 * tuple_count`, rounded up, in integer arithmetic: `tuple_count + ceil(tuple_count / 8)`.
  const std::size_t scaled_tuple_count = tuple_count + ((tuple_count + 7) / 8);
  const std::size_t slot_count =
      std::bit_ceil(std::max({scaled_tuple_count, partition_count.get_count(), std::size_t{2}}));

  assert(slot_count <= (std::size_t{1} << 32U) &&
         "slot_count_for() got so many tuples that the slot bits would overlap the Bloom tag bits 21 to 31.");
  return slot_count;
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
auto BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::size_for(
    std::size_t tuple_count, PartitionCount partition_count) -> TableSize {
  return TableSize{.tuple_count = tuple_count, .slot_count = slot_count_for(tuple_count, partition_count)};
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::BasicUnchainedHashTable(TableSize table_size)
    : slot_shift_{64U - static_cast<unsigned>(std::countr_zero(table_size.slot_count))},
      directory_(table_size.slot_count + 1),
      tuples_{table_size.tuple_count + 1} {
  assert((std::has_single_bit(table_size.slot_count) && table_size.slot_count >= 2) &&
         "The slot count must be a power of two, at least 2.");
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
void BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::set_sentinel() {
  DirectoryEntry sentinel{};
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the directory layout stores addresses as integers.
  sentinel.set_tuple_address(reinterpret_cast<std::uint64_t>(tuples_.get_elements().data()));
  directory_.get_elements().front() = sentinel;
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
void BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::zero_padding_tuple() {
  tuples_.get_elements().back() = Tuple{};
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
template <typename ForEachTuple>
void BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::build_slot_range(
    std::span<DirectoryEntry> slot_entries, std::span<Tuple> slot_tuples, ForEachTuple for_each_tuple) {
  const std::span<DirectoryEntry> directory = directory_.get_elements();

  // The build is a counting sort by slot index (function `postProcessBuild` in Figure 10): count the tuples per slot,
  // turn the counts into range starts with an exclusive prefix sum, then copy every tuple to the current start of its
  // slot's range and advance that start. The paper reads a hash that is stored in the tuple. The optimized build
  // computes the hash again instead, which takes one `crc32` instruction and one multiplication and keeps the
  // tuple at 32 bytes; the paper build (`PaperBuildPolicy`) stores the hashes of its range and reuses them.

  // `stored_hashes[i]` = the hash of the i-th tuple that `for_each_tuple` visits; filled only for the paper build,
  // whose two passes then read the hash from the tuple's side array as in Figure 10.
  // NOLINTNEXTLINE(misc-const-correctness): the declaration is shared by both policies; the paper build fills it.
  std::vector<KeyHash> stored_hashes{};
  if constexpr (BuildPolicy::kStoreBuildHashes) {
    stored_hashes.reserve(slot_tuples.size());
  }

  // Phase 1: count the bytes of every slot's tuples in the upper bits of its entry, and add every tuple's tag to its
  // slot's filter.
  std::ranges::fill(slot_entries, DirectoryEntry{});
  // Count one tuple in the slot of `hash`, so that the two policy variants below share the counting step.
  const auto count_build_tuple = [this, directory](KeyHash hash) {
    directory[get_slot_index(hash) + 1].count_tuple(kBloomTagTable.get_tag(hash));
  };
  if constexpr (BuildPolicy::kStoreBuildHashes) {
    for_each_tuple([&count_build_tuple, &stored_hashes](const Tuple& build_tuple) {
      const KeyHash hash = compute_key_hash(build_tuple.key);
      stored_hashes.push_back(hash);
      count_build_tuple(hash);
    });
  } else {
    for_each_tuple(
        [&count_build_tuple](const Tuple& build_tuple) { count_build_tuple(compute_key_hash(build_tuple.key)); });
  }

  // Phase 2: replace every byte count by the address where the slot's range starts, which is the start of
  // `slot_tuples` plus all byte counts before the slot.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the directory layout stores addresses as integers.
  const auto first_tuple_address = reinterpret_cast<std::uint64_t>(slot_tuples.data());
  std::uint64_t next_range_address = first_tuple_address;
  for (DirectoryEntry& slot_entry : slot_entries) {
    const std::uint64_t slot_byte_count = slot_entry.get_counted_byte_count();
    slot_entry.set_tuple_address(next_range_address);
    next_range_address += slot_byte_count;
  }
  assert(next_range_address - first_tuple_address == slot_tuples.size_bytes() &&
         "The slot byte counts of build_slot_range() do not add up to the size of its tuples.");

  // Optimization E026: load the target range into the cache before the copy writes to it in random order.
  // Source: Chen et al., "Improving Hash Join Performance through Prefetching", ICDE 2004.
  // Evidence: research/experiments/026-prefetch-again/ab.csv.
  if constexpr (BuildPolicy::kPrefetchCopyTarget) {
    prefetch_for_writing(std::as_bytes(slot_tuples));
  }

  // Phase 3: copy every tuple to the current start of its slot's range, then advance that start by one. Once all
  // tuples of a slot are copied, its address has moved from the start to the end of its range, which is
  // the meaning that probes expect.
  // Copy `build_tuple` into the slot of `hash`, so that the two policy variants below share the copying step.
  const auto copy_build_tuple = [this, directory](const Tuple& build_tuple, KeyHash hash) {
    DirectoryEntry& slot_entry = directory[get_slot_index(hash) + 1];
    *slot_entry.get_tuple_address() = build_tuple;
    slot_entry.advance_past_tuple();
  };
  if constexpr (BuildPolicy::kStoreBuildHashes) {
    std::size_t visited_tuple_index = 0;
    for_each_tuple([&copy_build_tuple, &stored_hashes, &visited_tuple_index](const Tuple& build_tuple) {
      copy_build_tuple(build_tuple, stored_hashes[visited_tuple_index]);
      ++visited_tuple_index;
    });
  } else {
    for_each_tuple([&copy_build_tuple](const Tuple& build_tuple) {
      copy_build_tuple(build_tuple, compute_key_hash(build_tuple.key));
    });
  }

  assert(slot_entries.back().get_tuple_address() == std::to_address(slot_tuples.end()) &&
         "The last slot of a range must end at the last tuple of the range.");
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
void BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::build_partitions(
    const BasicPartitionedBuildSide<Tuple, CollectionPolicy>& build_side, WorkerTeam& team) {
  // A partition's tuples start behind the tuples of all earlier partitions (`prevCount` in Figure 10).
  const std::vector<std::size_t> tuple_counts = build_side.count_tuples_per_partition();
  std::vector<std::size_t> first_tuple_indices(tuple_counts.size());
  std::exclusive_scan(tuple_counts.begin(), tuple_counts.end(), first_tuple_indices.begin(), std::size_t{0});
  const std::size_t slots_per_partition = count_directory_slots() / tuple_counts.size();

  team.run_jobs(tuple_counts.size(), [&](std::size_t /*worker_index*/, std::size_t partition_index) {
    // The partition index and the slot index are both the highest hash bits, so the slots of a partition are adjacent.
    const std::span<DirectoryEntry> slot_entries =
        directory_.get_elements().subspan(1 + (partition_index * slots_per_partition), slots_per_partition);
    const std::span<Tuple> slot_tuples =
        tuples_.get_elements().subspan(first_tuple_indices[partition_index], tuple_counts[partition_index]);
    build_slot_range(slot_entries, slot_tuples, [&build_side, partition_index](auto visit_tuple) {
      build_side.for_each_tuple(partition_index, visit_tuple);
    });
  });
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
PartitionCount BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::partition_count_for(
    std::span<const Tuple> build_tuples) {
  constexpr std::size_t kLargestPartitionByteCount = std::size_t{1} << 17U;
  return PartitionCount::round_up((build_tuples.size_bytes() + kLargestPartitionByteCount - 1) /
                                  kLargestPartitionByteCount);
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::BasicUnchainedHashTable(
    std::span<const Tuple> build_tuples)
    : BasicUnchainedHashTable(size_for(build_tuples.size(), partition_count_for(build_tuples))) {
  set_sentinel();

  const PartitionCount partition_count = partition_count_for(build_tuples);
  if (partition_count.get_count() > 1) {
    WorkerTeam calling_thread_only{1};
    build_partitions(
        BasicPartitionedBuildSide<Tuple, CollectionPolicy>{build_tuples, partition_count, calling_thread_only},
        calling_thread_only);
    zero_padding_tuple();
    return;
  }
  build_slot_range(directory_.get_elements().subspan(1), tuples_.get_elements().first(build_tuples.size()),
                   [build_tuples](auto visit_tuple) {
                     for (const Tuple& build_tuple : build_tuples) {
                       visit_tuple(build_tuple);
                     }
                   });
  zero_padding_tuple();
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::BasicUnchainedHashTable(
    const BasicPartitionedBuildSide<Tuple, CollectionPolicy>& build_side, WorkerTeam& team)
    : BasicUnchainedHashTable(size_for(build_side.count_tuples(), build_side.get_partition_count())) {
  set_sentinel();
  build_partitions(build_side, team);
  zero_padding_tuple();
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
std::vector<Payload> BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::lookup(Key key) const {
  // Nothing is assumed about the argument: every key is legal.
  std::vector<Payload> matching_payloads{};
  for_each_match<true>(key, [&matching_payloads](Payload payload) { matching_payloads.push_back(payload); });
  return matching_payloads;
}

// `count_matches` and `count_matches_without_filter` are defined in the header (experiment 029).

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
bool BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::could_contain(Key key) const {
  // Nothing is assumed about the argument: every key is legal.
  const KeyHash hash = compute_key_hash(key);
  return get_slot_entry(hash).could_contain(kBloomTagTable.get_tag(hash));
}

//______________________________________________________________________________________
template <typename Tuple, typename BuildPolicy, typename CollectionPolicy>
std::size_t BasicUnchainedHashTable<Tuple, BuildPolicy, CollectionPolicy>::get_slot_count() const {
  return count_directory_slots();
}

// The tables are compiled here for every size that `SizedBuildTuple` allows.
template class BasicUnchainedHashTable<SizedBuildTuple<32>>;
template class BasicUnchainedHashTable<SizedBuildTuple<16>>;
template class BasicUnchainedHashTable<SizedBuildTuple<64>>;
template class BasicUnchainedHashTable<SizedBuildTuple<128>>;
template class BasicUnchainedHashTable<SizedBuildTuple<256>>;
template class BasicUnchainedHashTable<NarrowBuildTuple>;
template class BasicUnchainedHashTable<SizedBuildTuple<32>, PaperBuildPolicy, PaperCollectionPolicy>;

}  // namespace dse
