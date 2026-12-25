#ifndef DSE_UNCHAINED_HASH_TABLE_H
#define DSE_UNCHAINED_HASH_TABLE_H

#include <algorithm>  // std::min, std::ranges::fill
#include <array>      // std::array
#include <cassert>    // assert
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint64_t
#include <memory>     // std::to_address
#include <ranges>     // std::views::iota, std::views::stride
#include <span>       // std::span
#include <vector>     // std::vector

#include "bloom_tag.h"               // dse::BloomTag, dse::kBloomTagTable
#include "join_tuple.h"              // dse::BuildTuple, dse::NarrowBuildTuple, dse::Payload, dse::ProbeTuple
#include "key_hash.h"                // dse::KeyHash, dse::compute_key_hash
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::PartitionedBuildSide
#include "uninitialized_array.h"     // dse::UninitializedArray
#include "worker_team.h"             // dse::WorkerTeam

namespace dse {

// Represents how a table is built: the optimized build of this project.
struct OptimizedBuildPolicy {
  static constexpr bool kPrefetchCopyTarget = true;  // The prefetching kept by experiment 026.
  static constexpr bool kStoreBuildHashes = false;   // Each build pass computes the hashes again.
};

// Represents the build exactly as Birler et al. describe it (Figure 10): the tuple carries its hash, so no pass
// computes it again, and no prefetch loads the copy target. The paper states no prefetch for the copy.
struct PaperBuildPolicy {
  static constexpr bool kPrefetchCopyTarget = false;
  static constexpr bool kStoreBuildHashes = true;
};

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
// As in the paper, a directory entry stores the range end as an address, so that a probe needs no address computation.
// Source: Birler et al., Section 3.1 and Figure 4.
// Evidence: research/experiments/002-directory-addresses/ab.csv (probe_hit_m1_ns: 16.01 -> 14.34).
//
// The addresses point into `tuples_`, so the table cannot be copied; a move keeps them valid, because a moved
// array hands over its storage.
template <typename Tuple, typename BuildPolicy = OptimizedBuildPolicy,
          typename CollectionPolicy = OptimizedCollectionPolicy>
class BasicUnchainedHashTable {
 public:
  using Key = decltype(Tuple::key);  // The key type of the build tuples, which is also the type of the probe keys.

 private:
  // Represents one directory entry: the end address of the tuple range of one slot in the upper 48 bits, and the
  // Bloom filter of the slot in the lower 16 bits (Section 3.1). User-space addresses on x86-64 Linux fit into 48 bits.
  //
  // During the build, the upper 48 bits first hold the number of bytes that the tuples of the slot occupy, then the
  // start address of the range, and at the end the end address of the range (see `build()`).
  class DirectoryEntry {
   private:
    static constexpr unsigned kFilterBitCount = 16;  // The number of low bits that hold the Bloom filter.
    static constexpr std::uint64_t kFilterMask = (std::uint64_t{1} << kFilterBitCount) - 1;  // Selects the filter.
    // One past the largest address or byte count that fits into the upper 48 bits.
    static constexpr std::uint64_t kAddressLimit = std::uint64_t{1} << (64U - kFilterBitCount);

    std::uint64_t packed_bits_{0};  // Address or byte count in bits 16 to 63, Bloom filter in bits 0 to 15.

    //______________________________________________________________________________________
    // Return the upper 48 bits: an address, or a byte count while the build counts tuples.
    [[nodiscard]] std::uint64_t unpack_upper_bits() const { return packed_bits_ >> kFilterBitCount; }

    //______________________________________________________________________________________
    // Return the bits of `tag` that the filter lacks; 0 means that `tag` passes the filter.
    [[nodiscard]] std::uint64_t find_missing_tag_bits(BloomTag tag) const { return tag.bits & ~packed_bits_; }

    //______________________________________________________________________________________
    // Add the bits of `tag` to the filter, keeping the upper 48 bits.
    void merge_into_filter(BloomTag tag) { packed_bits_ |= tag.bits; }

    //______________________________________________________________________________________
    // Store `upper_bits` in the upper 48 bits, keeping the filter.
    // Requires: `upper_bits` fits into 48 bits.
    void pack_upper_bits(std::uint64_t upper_bits) {
      assert(upper_bits < kAddressLimit && "pack_upper_bits() got an address that does not fit into 48 bits.");
      packed_bits_ = (upper_bits << kFilterBitCount) | (packed_bits_ & kFilterMask);
    }

    //______________________________________________________________________________________
    // Add the size of one tuple to the upper 48 bits in place (Figure 10, lines 6 and 23); one addition suffices,
    // because the upper bits cannot carry into the filter.
    // Requires: the sum still fits into 48 bits.
    void add_tuple_size() {
      assert(unpack_upper_bits() + sizeof(Tuple) < kAddressLimit &&
             "add_tuple_size() would overflow the 48 bits that hold the address.");
      packed_bits_ += std::uint64_t{sizeof(Tuple)} << kFilterBitCount;
    }

   public:
    //______________________________________________________________________________________
    // Construct an entry with byte count 0 and an empty filter, so that every slot starts with no tuples.
    DirectoryEntry() = default;

    //______________________________________________________________________________________
    // Return the number of bytes that the counted tuples of the slot occupy.
    // Requires: the build is still counting, so that the upper 48 bits hold no address yet.
    [[nodiscard]] std::uint64_t get_counted_byte_count() const { return unpack_upper_bits(); }

    //______________________________________________________________________________________
    // Return the address that the entry holds: the end of the slot's range once the table is built.
    // The raw pointer is dictated by the layout, which packs the address and the filter into one 64-bit word.
    [[nodiscard]] Tuple* get_tuple_address() const {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr): see above.
      return reinterpret_cast<Tuple*>(unpack_upper_bits());
    }

    //______________________________________________________________________________________
    // Return whether `tag` may belong to a tuple of this slot: every bit of `tag` is set in the filter.
    //
    // `find_missing_tag_bits` computes `tag & ~filter`; on x86 with BMI1 this is one `andn`
    // (Figure 6, line 5). An empty slot has an all-zero filter, and every tag has 4 set bits, so the same test also
    // rejects every empty slot without a separate check.
    [[nodiscard]] bool could_contain(BloomTag tag) const { return find_missing_tag_bits(tag) == 0; }

    //______________________________________________________________________________________
    // Count one more tuple of this slot and add its `tag` to the filter, so that the tuple passes `could_contain`.
    void count_tuple(BloomTag tag) {
      add_tuple_size();
      merge_into_filter(tag);
    }

    //______________________________________________________________________________________
    // Move the address past the tuple that was just copied to it, keeping the filter.
    void advance_past_tuple() { add_tuple_size(); }

    //______________________________________________________________________________________
    // Replace the upper 48 bits by `tuple_address`, keeping the filter.
    // Requires: `tuple_address` fits into 48 bits.
    void set_tuple_address(std::uint64_t tuple_address) { pack_upper_bits(tuple_address); }
  };

  // Represents the sizes of the two arrays of a table. Only `size_for` creates it.
  struct TableSize {
    std::size_t tuple_count{};  // The number of build tuples.
    std::size_t slot_count{};   // The number of directory slots without the sentinel; a power of two, at least 2.
  };

  // The number of high hash bits that are shifted out to obtain the slot index: `64 - log2(slot count)`.
  // At least 32, so that the slot bits never overlap the tag bits 21 to 31 (see `BloomTagTable::get_tag`).
  unsigned slot_shift_;

  // `directory_[s + 1]` = the entry of slot `s`; its address is the end of the slot's range in `tuples_`.
  // `directory_[0]` is a sentinel whose address is always the start of `tuples_`: it is the range end of the imaginary
  // slot `-1`, so that slot 0 reads its range start like every other slot, without a branch (Section 3.3.3).
  UninitializedArray<DirectoryEntry> directory_;

  // All build tuples, ordered by slot; the tuples of slot `s` occupy the addresses
  // `[directory_[s].get_tuple_address(), directory_[s + 1].get_tuple_address())`.
  //
  // Optimization E003: the storage is not zeroed first, because `build()` writes every tuple exactly once.
  // Source: Birler et al., Section 3.5 (the first access to fresh memory should be a write).
  // Evidence: research/experiments/003-uninitialized-tuple-storage/ab.csv.
  //
  // One zeroed padding tuple follows the build tuples, so that `count_matches` may read the tuple behind any range.
  UninitializedArray<Tuple> tuples_;

  //______________________________________________________________________________________
  // Return the slot count for `tuple_count` tuples: `2^ceil(log2(1.125 * tuple_count))`, at least 2, so that the
  // expected load factor is about 0.65 (Figure 7). It is at least the partition count, so that every partition covers
  // whole slots.
  // Requires: the slot count is at most `2^32`, so that slot bits and tag bits do not overlap.
  [[nodiscard]] static std::size_t slot_count_for(std::size_t tuple_count, PartitionCount partition_count);

  //______________________________________________________________________________________
  // Return the slot index of `hash`: its `64 - slot_shift_` highest bits.
  [[nodiscard]] std::size_t get_slot_index(KeyHash hash) const { return hash.bits >> slot_shift_; }

  //______________________________________________________________________________________
  // Return the number of slots: the directory holds one entry per slot plus the sentinel.
  [[nodiscard]] std::size_t count_directory_slots() const { return directory_.get_elements().size() - 1; }

  //______________________________________________________________________________________
  // Return the sizes of a table for `tuple_count` tuples.
  [[nodiscard]] static TableSize size_for(std::size_t tuple_count, PartitionCount partition_count);

  //______________________________________________________________________________________
  // Construct a table of `table_size`. Neither array is written yet, so that the thread that builds a range of slots is
  // the first one to access its memory.
  explicit BasicUnchainedHashTable(TableSize table_size);

  //______________________________________________________________________________________
  // Let the sentinel entry mark the start of `tuples_`.
  void set_sentinel();

  //______________________________________________________________________________________
  // Zero the padding tuple behind the build tuples. Called after the build: an earlier write would make the kernel map
  // and zero the last huge page long before the build uses this page.
  void zero_padding_tuple();

  //______________________________________________________________________________________
  // Build the directory entries in `slot_entries` and copy their tuples into `slot_tuples`, ordered by slot. Different
  // ranges of slots share no memory, so that several threads can build one range each without synchronization.
  //
  // `for_each_tuple(visit)` calls `visit` with every build tuple of these slots, in the same order on every call.
  // Requires: `slot_entries` is a part of `directory_` without the sentinel, `slot_tuples` is the part of `tuples_`
  // behind the tuples of all earlier slots, and it has as many elements as `for_each_tuple` visits tuples.
  template <typename ForEachTuple>
  void build_slot_range(std::span<DirectoryEntry> slot_entries, std::span<Tuple> slot_tuples,
                        ForEachTuple for_each_tuple);

  //______________________________________________________________________________________
  // Build the whole table from `build_side`; the workers of `team` build one partition each at a time.
  // Requires: the table was sized for `build_side`, and the sentinel is set.
  void build_partitions(const BasicPartitionedBuildSide<Tuple, CollectionPolicy>& build_side, WorkerTeam& team);

  //______________________________________________________________________________________
  // Return the partition count for a build with one thread: partitions of at most 128 KiB of tuples on average.
  //
  // Optimization E009: partitions that fit into the L2 cache together with their directory range are built with few
  // cache misses, which saves more time than the additional copy of every tuple costs.
  // Source: Birler et al., Section 4 (partitions that exceed the lower-level caches slow down the copy).
  // Evidence: research/experiments/009-partition-single-threaded-build/ab.csv.
  [[nodiscard]] static PartitionCount partition_count_for(std::span<const Tuple> build_tuples);

  //______________________________________________________________________________________
  // Return the entry of the slot that `hash` selects.
  [[nodiscard]] DirectoryEntry get_slot_entry(KeyHash hash) const {
    return directory_.get_elements()[get_slot_index(hash) + 1];
  }

  //______________________________________________________________________________________
  // Return the tuples of the slot that `hash` selects, in `tuples_` order.
  [[nodiscard]] std::span<const Tuple> get_slot_tuples(KeyHash hash) const {
    const std::size_t slot_index = get_slot_index(hash);
    // The entry before the slot's own entry holds the range start (the sentinel `directory_[0]` for slot 0).
    const Tuple* const range_start = directory_.get_elements()[slot_index].get_tuple_address();
    const Tuple* const range_end = directory_.get_elements()[slot_index + 1].get_tuple_address();
    [[maybe_unused]] const std::span<const Tuple> all_tuples = tuples_.get_elements();  // Read by the assert only.
    assert((all_tuples.data() <= range_start && range_start <= range_end &&
            range_end <= std::to_address(all_tuples.end())) &&
           "get_slot_tuples() read a slot range that is reversed or lies outside the tuple array.");
    return std::span<const Tuple>{range_start, range_end};
  }

  //______________________________________________________________________________________
  // Return the number of tuples in `slot_tuples` whose key equals `key`.
  //
  // Optimization E045: compare the first two tuples of the slot without a branch, and loop only over the tuples behind
  // them. With about 0.7 tuples per slot, a slot that passes the filter holds one, two or three tuples in random order,
  // so the exit branch of a plain loop is mispredicted in most probes. A second tuple that lies behind the range is
  // read, but the length test excludes it from the count.
  // Source: Ross, "Conjunctive Selection Conditions in Main Memory", PODS 2002 (`&` instead of a branch).
  // Evidence: research/experiments/045-branch-free-scan/ab.csv.
  // Requires: `slot_tuples` is the range of a slot whose filter let a tag pass, so it is not empty.
  [[nodiscard]] static std::size_t count_key_in_slot(std::span<const Tuple> slot_tuples, Key key) {
    assert(!slot_tuples.empty() && "A slot whose filter lets a tag pass must hold at least one tuple.");
    constexpr std::size_t kBranchFreeTupleCount = 2;
    // The padding tuple behind the last build tuple keeps this view inside the storage.
    const std::span<const Tuple, kBranchFreeTupleCount> first_tuples{slot_tuples.data(), kBranchFreeTupleCount};
    std::size_t matching_tuple_count =
        static_cast<std::size_t>(first_tuples[0].key == key) +
        (static_cast<std::size_t>(slot_tuples.size() > 1) & static_cast<std::size_t>(first_tuples[1].key == key));
    if (slot_tuples.size() > kBranchFreeTupleCount) {
      for (const Tuple& slot_tuple : slot_tuples.subspan(kBranchFreeTupleCount)) {
        if (slot_tuple.key == key) {
          ++matching_tuple_count;
        }
      }
    }
    return matching_tuple_count;
  }

  //______________________________________________________________________________________
  // Call `on_candidate(probe_index, key, slot_tuples)` for every element of `probe_elements` whose key passes the
  // filter, in input order, and return the number of these elements. `get_key(element)` returns the key of an element,
  // and `slot_tuples` are the tuples to compare with it. The stages are described at `count_matches_batched`;
  // `on_candidate` runs in the last one.
  template <std::size_t kBlockSize, typename ProbeElement, typename GetKey, typename OnCandidate>
  std::size_t visit_candidate_slots(std::span<const ProbeElement> probe_elements, GetKey get_key,
                                    OnCandidate on_candidate) const {
    static_assert(kBlockSize > 0, "A block must hold at least one key.");
    // Represents a key that passed the filter of its slot.
    struct Candidate {
      std::span<const Tuple> slot_tuples{};  // The tuples to compare with the key.
      std::size_t probe_index{};             // The position of the key in `probe_elements`.
    };
    constexpr int kForReading = 0;
    constexpr int kIntoAllCacheLevels = 3;
    std::array<KeyHash, kBlockSize> hashes{};        // `hashes[i]` = the hash of key `i` of the current block.
    std::array<Candidate, kBlockSize> candidates{};  // The first `candidate_count` elements are valid.
    std::size_t visited_element_count = 0;           // The candidates of all blocks so far.
    const std::span<const DirectoryEntry> directory = directory_.get_elements();

    for (const std::size_t block_start :
         std::views::iota(std::size_t{0}, probe_elements.size()) | std::views::stride(kBlockSize)) {
      const std::size_t block_size = std::min(kBlockSize, probe_elements.size() - block_start);
      const std::span<const ProbeElement> block_elements = probe_elements.subspan(block_start, block_size);
      // Stage 1: hash every key and prefetch its directory entry.
      for (const std::size_t block_index : std::views::iota(std::size_t{0}, block_size)) {
        const KeyHash hash = compute_key_hash(get_key(block_elements[block_index]));
        hashes[block_index] = hash;
        __builtin_prefetch(&directory[get_slot_index(hash) + 1], kForReading, kIntoAllCacheLevels);
      }
      // Stage 2: collect the keys that pass the filter, without a branch.
      std::size_t candidate_count = 0;
      for (const std::size_t block_index : std::views::iota(std::size_t{0}, block_size)) {
        const KeyHash hash = hashes[block_index];
        candidates[candidate_count] =
            Candidate{.slot_tuples = get_slot_tuples(hash), .probe_index = block_start + block_index};
        candidate_count += static_cast<std::size_t>(get_slot_entry(hash).could_contain(kBloomTagTable.get_tag(hash)));
      }
      const std::span<const Candidate> block_candidates = std::span{candidates}.first(candidate_count);
      for (const Candidate& candidate : block_candidates) {
        // The scan always reads two tuples, and the second one can lie on the next cache line.
        const std::span<const Tuple, 2> first_tuples{candidate.slot_tuples.data(), 2};
        __builtin_prefetch(first_tuples.data(), kForReading, kIntoAllCacheLevels);
        __builtin_prefetch(&first_tuples[1], kForReading, kIntoAllCacheLevels);
      }
      visited_element_count += candidate_count;
      // Stage 3: scan the tuples of the collected keys.
      for (const Candidate& candidate : block_candidates) {
        on_candidate(candidate.probe_index, get_key(probe_elements[candidate.probe_index]), candidate.slot_tuples);
      }
    }
    return visited_element_count;
  }

  //______________________________________________________________________________________
  // Call `on_match` with the payload of every tuple whose key equals `key`, so that every query reuses one probe.
  // Return whether the slot was scanned, that is, whether the key passed the filter.
  //
  // This is the probe of Figure 4: one shift for the slot, one load for the entry, the Bloom filter test, and only
  // if the test passes, a scan over the contiguous range of the slot. `kUseFilter = false` skips the filter test, for
  // the ablation of Figure 5; an empty slot then yields an empty range, so the result stays the same.
  template <bool kUseFilter, typename OnMatch>
  bool for_each_match(Key key, OnMatch on_match) const {
    const KeyHash hash = compute_key_hash(key);
    // The entry of the slot is loaded once (experiment 029): it carries the filter test and the end of the
    // range, and the entry before it carries the start, so no second load of the same entry follows.
    const std::size_t slot_index = get_slot_index(hash);
    const DirectoryEntry slot_entry = directory_.get_elements()[slot_index + 1];
    if constexpr (kUseFilter) {
      if (!slot_entry.could_contain(kBloomTagTable.get_tag(hash))) {
        return false;
      }
    }

    const Tuple* const range_start = directory_.get_elements()[slot_index].get_tuple_address();
    const Tuple* const range_end = slot_entry.get_tuple_address();
    [[maybe_unused]] const std::span<const Tuple> all_tuples = tuples_.get_elements();  // Read by the assert only.
    assert((all_tuples.data() <= range_start && range_start <= range_end &&
            range_end <= std::to_address(all_tuples.end())) &&
           "for_each_match() read a slot range that is reversed or lies outside the tuple array.");
    // Different keys can share a slot, so every tuple of the range is compared.
    for (const Tuple& slot_tuple : std::span<const Tuple>{range_start, range_end}) {
      if (slot_tuple.key == key) {
        on_match(slot_tuple.payload);
      }
    }
    return true;
  }

 public:
  //______________________________________________________________________________________
  // Construct the table from all tuples of the build side, so that it can be probed afterward.
  // The table copies the tuples; `build_tuples` may be destroyed afterward.
  // Requires: `build_tuples.size() <= 2^32 / 1.125`, so that the directory has at most `2^32` slots.
  explicit BasicUnchainedHashTable(std::span<const Tuple> build_tuples);

  //______________________________________________________________________________________
  // Construct the table from `build_side`; the workers of `team` build one partition each at a time (Section 3.3).
  // The table copies the tuples; `build_side` may be destroyed afterward.
  // Requires: `build_side` holds at most `2^32 / 1.125` tuples.
  BasicUnchainedHashTable(const BasicPartitionedBuildSide<Tuple, CollectionPolicy>& build_side, WorkerTeam& team);

  ~BasicUnchainedHashTable() = default;  // DESTRUCTOR

  // A copied directory would still point into the tuple array of the original table.
  BasicUnchainedHashTable(const BasicUnchainedHashTable&) = delete;             // COPY-CONSTRUCTOR
  BasicUnchainedHashTable& operator=(const BasicUnchainedHashTable&) = delete;  // COPY-ASSIGNMENT

  // A moved-from table may only be destroyed or assigned to.
  BasicUnchainedHashTable(BasicUnchainedHashTable&&) noexcept = default;             // MOVE-CONSTRUCTOR
  BasicUnchainedHashTable& operator=(BasicUnchainedHashTable&&) noexcept = default;  // MOVE-ASSIGNMENT

  //______________________________________________________________________________________
  // Call `on_match` with the payload of every tuple whose key equals `key`, in slot-range order, with the Bloom
  // filter tested first, so that a query operator can materialize matches inside the probe instead of allocating
  // one vector per probe key through `lookup`. Defined here for the same reason as `count_matches`: a caller with
  // a probe loop can inline the probe.
  //
  // Return whether `key` passed the filter. A key with a match always passes; a key without a match rarely does.
  template <typename OnMatch>
  bool for_each_match(Key key, OnMatch on_match) const {
    // Nothing is assumed about the arguments: every key is legal, and `on_match` is only called.
    // The second explicit template argument selects the private filtered probe over this overload.
    return for_each_match<true, OnMatch>(key, on_match);
  }

  //______________________________________________________________________________________
  // Do the same as `for_each_match_batched`, but probe the table only once for several probe tuples in a row with the
  // same key. Return the number of probe tuples whose key passed the filter.
  //
  // Optimization E055: the probe side often holds rows with the same key next to each other, for example the line items
  // of one order. Only the first key of such a run goes through the stages of the block probe. Evidence:
  // research/experiments/055-runs-in-the-block-probe/.
  template <std::size_t kBlockSize = 32, typename OnMatch>
  std::size_t for_each_match_batched_by_runs(std::span<const ProbeTuple> probe_tuples, OnMatch on_match) const {
    constexpr std::size_t kMaxTupleCountPerStep = 1024;
    std::size_t candidate_count = 0;
    for (const std::size_t step_start :
         std::views::iota(std::size_t{0}, probe_tuples.size()) | std::views::stride(kMaxTupleCountPerStep)) {
      const std::span<const ProbeTuple> step_tuples =
          probe_tuples.subspan(step_start, std::min(kMaxTupleCountPerStep, probe_tuples.size() - step_start));
      // `run_starts[r]` = the index of the first tuple of run `r`; the element behind the last run is the tuple count.
      // The first tuple always starts a run, and every later one is written, but kept only if its key is new.
      std::array<std::size_t, kMaxTupleCountPerStep + 1> run_starts{};
      std::size_t run_count = 1;
      for (const std::size_t tuple_index : std::views::iota(std::size_t{1}, step_tuples.size())) {
        run_starts[run_count] = tuple_index;
        run_count += static_cast<std::size_t>(step_tuples[tuple_index].key != step_tuples[tuple_index - 1].key);
      }
      run_starts[run_count] = step_tuples.size();
      visit_candidate_slots<kBlockSize>(
          std::span<const std::size_t>{run_starts}.first(run_count),
          [step_tuples](std::size_t run_start) { return step_tuples[run_start].key; },
          [&](std::size_t run_index, Key key, std::span<const Tuple> slot_tuples) {
            const std::size_t run_start = run_starts[run_index];
            const std::size_t run_length = run_starts[run_index + 1] - run_start;
            candidate_count += run_length;
            for (const ProbeTuple& probe_tuple : step_tuples.subspan(run_start, run_length)) {
              for (const Tuple& slot_tuple : slot_tuples) {
                if (slot_tuple.key == key) {
                  on_match(probe_tuple, slot_tuple.payload);
                }
              }
            }
          });
    }
    return candidate_count;
  }

  //______________________________________________________________________________________
  // Return all payloads stored under `key`, in no particular order; empty if `key` was never inserted.
  [[nodiscard]] std::vector<Payload> lookup(Key key) const;

  //______________________________________________________________________________________
  // Return the number of tuples stored under `key`, without allocating memory.
  //
  // Defined here, next to `for_each_match`, so that a caller with a probe loop (a benchmark, a query operator)
  // can inline the probe and keep the hash seeds, the mixing constant and the tag table address in registers
  // across probes (experiment 029), as the operator of Birler et al. does.
  [[nodiscard]] std::size_t count_matches(Key key) const {
    // Nothing is assumed about the argument: every key is legal.
    //
    // The filter is tested on its own entry load, before any range is formed (experiment 029), so that the probe
    // segment stays close to the five instructions and branch of Birler et al.: measured in the server release
    // binary as seven instructions and a branch, with one miss iteration of the probe loop at 20 instructions
    // instead of 26. The compiler keeps an entry-offset `lea` for the range loads and a second `andn` whose
    // result seeds the match counter; removing those two needs hand-written assembly.
    // Source: Birler et al., Figures 4 and 6. Evidence: research/experiments/029-five-instruction-filter/ab.csv.
    const KeyHash hash = compute_key_hash(key);
    if (!directory_.get_elements()[get_slot_index(hash) + 1].could_contain(kBloomTagTable.get_tag(hash))) {
      return 0;
    }
    return count_key_in_slot(get_slot_tuples(hash), key);
  }

  //______________________________________________________________________________________
  // Write the match count of every key in `probe_keys` to the same position of `match_counts`. The keys are probed in
  // blocks of `kBlockSize` keys and three stages, so that a stage never waits for memory that only it requested:
  // compute every hash and prefetch its directory entry, collect the keys that pass the filter and prefetch their
  // tuples, scan the tuples of the collected keys.
  // Source: Birler et al., Section 3.2 ("pipelined probes"); Chen et al., "Improving Hash Join Performance through
  // Prefetching", ICDE 2004 (group prefetching).
  //
  // Optimization E039: every key is written to the next free place of the candidate list, and the place is kept only if
  // the key passes the filter. The filter result is therefore data and not a branch, which half of the probes would
  // mispredict if half of the keys have a match.
  // Source: Ross, "Conjunctive Selection Conditions in Main Memory", PODS 2002.
  // Evidence: research/experiments/039-batched-probe-tuning/.
  // Requires: `match_counts` has as many elements as `probe_keys`.
  template <std::size_t kBlockSize = 32>
  void count_matches_batched(std::span<const Key> probe_keys, std::span<std::size_t> match_counts) const {
    assert(match_counts.size() == probe_keys.size() &&
           "count_matches_batched() needs exactly one place per probe key for the match counts.");
    // A key that does not pass the filter is not visited below, so its count has to be zero already.
    std::ranges::fill(match_counts, std::size_t{0});
    visit_candidate_slots<kBlockSize>(
        probe_keys, [](Key key) { return key; },
        [match_counts](std::size_t probe_index, Key key, std::span<const Tuple> slot_tuples) {
          match_counts[probe_index] = count_key_in_slot(slot_tuples, key);
        });
  }

  //______________________________________________________________________________________
  // Call `on_match(probe_tuple, build_payload)` for every pair of a tuple in `probe_tuples` and a build tuple with the
  // same key, in the order of `probe_tuples`. The keys are probed in blocks, as in `count_matches_batched`.
  // Return the number of probe tuples whose key passed the filter.
  template <std::size_t kBlockSize = 32, typename OnMatch>
  std::size_t for_each_match_batched(std::span<const ProbeTuple> probe_tuples, OnMatch on_match) const {
    // Nothing is assumed about the arguments: every key is legal, and `on_match` is only called.
    return for_each_tuple_match_batched<kBlockSize>(
        probe_tuples, [&on_match](const ProbeTuple& probe_tuple, const Tuple& build_tuple) {
          on_match(probe_tuple, build_tuple.payload);
        });
  }

  //______________________________________________________________________________________
  // Do the same as `for_each_match_batched`, but call `on_match(probe_tuple, build_tuple)` with the whole build tuple.
  template <std::size_t kBlockSize = 32, typename OnMatch>
  std::size_t for_each_tuple_match_batched(std::span<const ProbeTuple> probe_tuples, OnMatch on_match) const {
    // Nothing is assumed about the arguments: every key is legal, and `on_match` is only called.
    return visit_candidate_slots<kBlockSize>(
        probe_tuples, [](const ProbeTuple& probe_tuple) { return probe_tuple.key; },
        [&on_match, probe_tuples](std::size_t probe_index, Key key, std::span<const Tuple> slot_tuples) {
          for (const Tuple& slot_tuple : slot_tuples) {
            if (slot_tuple.key == key) {
              on_match(probe_tuples[probe_index], slot_tuple);
            }
          }
        });
  }

  //______________________________________________________________________________________
  // Return the match counts of every key in `probe_keys`, in input order.
  [[nodiscard]] std::vector<std::size_t> count_matches_batched(std::span<const Key> probe_keys) const {
    std::vector<std::size_t> match_counts(probe_keys.size(), std::size_t{0});
    count_matches_batched(probe_keys, match_counts);
    return match_counts;
  }

  //______________________________________________________________________________________
  // Return the same count as `count_matches`, but without testing the Bloom filter first, so that the benchmark of
  // Figure 5 can measure what the filter saves. Defined here for the same reason as `count_matches`.
  [[nodiscard]] std::size_t count_matches_without_filter(Key key) const {
    // Nothing is assumed about the argument: every key is legal.
    std::size_t matching_tuple_count = 0;
    for (const Tuple& slot_tuple : get_slot_tuples(compute_key_hash(key))) {
      if (slot_tuple.key == key) {
        ++matching_tuple_count;
      }
    }
    return matching_tuple_count;
  }

  //______________________________________________________________________________________
  // Return whether the Bloom filter of the slot of `key` lets `key` pass: `false` proves that `key` has no match;
  // `true` for a key without a match is a false positive. Exposed to measure the false-positive rate (Figure 7).
  [[nodiscard]] bool could_contain(Key key) const;

  //______________________________________________________________________________________
  // Return the number of directory slots, a power of two.
  [[nodiscard]] std::size_t get_slot_count() const;
};

// The table with the 32-byte tuples of the paper.
using UnchainedHashTable = BasicUnchainedHashTable<BuildTuple>;

// The table for 32-bit keys, with tuples of the same size (experiment 043).
using NarrowUnchainedHashTable = BasicUnchainedHashTable<NarrowBuildTuple>;

// The table as Birler et al. describe it, with the 32-byte tuples of the paper: paper build, paper collection,
// and no optimization of this project. The hash seeds and the chunk size are labelled assumptions (see
// `PaperCollectionPolicy`), because the paper states neither. It shares `compute_key_hash` with all other tables, so
// since experiment 037 it computes one digest per key where the paper's `hash64` computes two.
using PaperUnchainedHashTable = BasicUnchainedHashTable<BuildTuple, PaperBuildPolicy, PaperCollectionPolicy>;

}  // namespace dse

#endif  // DSE_UNCHAINED_HASH_TABLE_H
