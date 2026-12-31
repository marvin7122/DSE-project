#ifndef DSE_BUCKET_TABLE_H
#define DSE_BUCKET_TABLE_H

#ifdef __AVX2__
#include <immintrin.h>  // _mm256_* intrinsics
#endif

#include <algorithm>  // std::min, std::ranges::all_of
#include <array>      // std::array
#include <bit>        // std::bit_cast, std::countr_zero
#include <cassert>    // assert
#include <cstddef>    // offsetof, std::size_t
#include <cstdint>    // std::int64_t, std::uint32_t, std::uint64_t
#include <optional>   // std::optional
#include <ranges>     // std::views::iota, std::views::stride, std::views::zip
#include <span>       // std::span
#include <tuple>      // std::tuple_size_v

#include "adaptive_filter_choice.h"  // dse::AdaptiveFilterChoice, dse::ProbePath
#include "bloom_tag.h"               // dse::BloomTag, dse::kBloomTagTable
#include "home_bucket_filters.h"     // dse::HomeBucketFilters
#include "join_tuple.h"              // dse::JoinKey, dse::SizedBuildTuple, dse::collect_values
#include "key_hash.h"                // dse::KeyHash, dse::compute_key_hash
#include "partitioned_build_side.h"  // dse::BasicPartitionedBuildSide
#include "uninitialized_array.h"     // dse::UninitializedArray
#include "worker_team.h"             // dse::WorkerTeam

namespace dse {

// Represents what a table does with build tuples that have the same key.
enum class DuplicateKeys : std::uint8_t {
  kRefuse,   // The table cannot be built, because a probe would lose matches.
  kKeepOne,  // The table keeps any one of them, which is enough to find out whether a key exists.
};

// Represents a join table for unique build keys whose buckets are cache lines that hold the tuples themselves.
//
// Idea: a probe of the unchained table reads the directory and then the tuples, two places in main memory if the table
// is large. Here the hash selects a bucket of 64 bytes with the tuples, so most probes read one cache line. A full
// bucket continues in the next one. With unique keys, such chains stay short; duplicates would make them long, so the
// table refuses them, and the unchained table is the better choice.
//
// A free place holds `absent_key_`, a key that no build tuple has. The places of a bucket are filled in order, so a
// bucket has a free place if its last place is free.
//
// A probe for an absent key reads a bucket only to find nothing. So the table also holds a filter per bucket, which a
// thread tests before the bucket while many of its keys have no match (`AdaptiveFilterChoice`).
//
// Source: Ross, "Efficient Hash Probes on Modern Processors", ICDE 2007.
// Evidence: research/experiments/072-bucket-table/, research/experiments/113-filter-repaired/,
// research/experiments/120-bucket-filter-judged/.
template <typename BuildTupleType>
class BasicBucketTable {
 public:
  using Tuple = BuildTupleType;                                          // The type of the build tuples.
  using Values = decltype(collect_values(Tuple{}));                      // The payload and the carried columns.
  static constexpr std::size_t kValueCount = std::tuple_size_v<Values>;  // The number of values per tuple.

 private:
  static constexpr std::size_t kBucketBytes = 64;  // One cache line.
  static constexpr std::size_t kPlacesPerBucket = kBucketBytes / sizeof(Tuple);
  static_assert(kPlacesPerBucket >= 2 && kPlacesPerBucket * sizeof(Tuple) == kBucketBytes,
                "A bucket must hold several tuples and have no padding.");

  // Represents one cache line of tuples.
  struct Bucket {
    std::array<Tuple, kPlacesPerBucket> places{};  // The tuples, followed by free places.
  };

  JoinKey absent_key_;          // The key of a free place.
  unsigned bucket_shift_;       // The number of low hash bits that do not belong to the bucket index; at most 63.
  std::size_t partition_mask_;  // The number of buckets per partition, a power of two, minus 1.
  UninitializedArray<Bucket> buckets_;  // All buckets; the ones of a partition lie next to each other.
  HomeBucketFilters filters_;           // Over the keys whose search starts at each bucket.

  //______________________________________________________________________________________
  // Return the index of the bucket where the search for a key with `hash` starts.
  [[nodiscard]] std::size_t get_first_bucket(KeyHash hash) const { return hash.bits >> bucket_shift_; }

  //______________________________________________________________________________________
  // Return the index of the bucket where a chain continues after `bucket_index`: the next one of the same partition,
  // and the first one after the last. Chains stay in their partition, so that the partitions can be built
  // independently.
  [[nodiscard]] std::size_t get_next_bucket(std::size_t bucket_index) const {
    return (bucket_index & ~partition_mask_) | ((bucket_index + 1) & partition_mask_);
  }

  //______________________________________________________________________________________
  // Return one bit per place of `bucket`: bit `p` = whether place `p` holds `key`.
  [[nodiscard]] static unsigned find_places(const Bucket& bucket, JoinKey key) {
#ifdef __AVX2__
    if constexpr (kPlacesPerBucket == 4) {
      // Optimization E079: compare the four keys at once; for the loop below, GCC emits four scalar comparisons.
      // Source: Ross, "Efficient Hash Probes on Modern Processors", ICDE 2007.
      // Evidence: research/experiments/079-simd-bucket-compare/.
      static_assert(offsetof(Tuple, key) == 0 && sizeof(JoinKey) == 8, "The keys must be the even numbers of 64 bits.");
      // Represents the bucket as two vectors with two places each.
      struct BucketVectors {
        __m256i first_places;
        __m256i last_places;
      };
      const auto vectors = std::bit_cast<BucketVectors>(bucket);
      const __m256i searched_key = _mm256_set1_epi64x(std::bit_cast<std::int64_t>(key));
      // Take the results of the keys and leave out the ones of the values: places 0, 2, 1, 3.
      const __m256i key_results = _mm256_unpacklo_epi64(_mm256_cmpeq_epi64(vectors.first_places, searched_key),
                                                        _mm256_cmpeq_epi64(vectors.last_places, searched_key));
      constexpr int kPlacesInOrder = 0b11'01'10'00;
      return static_cast<unsigned>(
          _mm256_movemask_pd(_mm256_castsi256_pd(_mm256_permute4x64_epi64(key_results, kPlacesInOrder))));
    }
#endif
    unsigned place_bits = 0;
    for (const std::size_t place_index : std::views::iota(std::size_t{0}, kPlacesPerBucket)) {
      place_bits |= static_cast<unsigned>(bucket.places[place_index].key == key) << place_index;
    }
    return place_bits;
  }

  //______________________________________________________________________________________
  // Construct a table with `bucket_count` buckets that are not written yet, a power of two and at least 2, of which
  // every partition has `partition_bucket_count`.
  BasicBucketTable(JoinKey absent_key, std::size_t bucket_count, std::size_t partition_bucket_count);

  //______________________________________________________________________________________
  // Insert the tuples of partition `partition_index` of `build_side`. Return false if `duplicate_keys` refuses a key or
  // a chain gets too long; the partition is then incomplete.
  [[nodiscard]] bool build_partition(const BasicPartitionedBuildSide<Tuple>& build_side, std::size_t partition_index,
                                     DuplicateKeys duplicate_keys);

  static constexpr std::size_t kStepSize = 64;  // The keys whose cache misses overlap.

  //______________________________________________________________________________________
  // Search the key with number `probe_index`, whose chain starts at bucket `bucket_index`. Write its index and the
  // values of its match to place `match_count`, and count the place if there is a match.
  template <typename GetKey>
  void search_chain(std::size_t probe_index, GetKey get_key, std::size_t bucket_index,
                    std::span<std::uint32_t> matched_indices,
                    const std::array<std::span<std::uint64_t>, kValueCount>& matched_values,
                    std::size_t& match_count) const {
    const std::span<const Bucket> buckets = buckets_.get_elements();
    const JoinKey key = get_key(probe_index);
    unsigned place_bits = find_places(buckets[bucket_index], key);
    // A chain ends at a bucket with a free place. Few chains are longer than one bucket.
    while (place_bits == 0 && buckets[bucket_index].places.back().key != absent_key_) {
      bucket_index = get_next_bucket(bucket_index);
      place_bits = find_places(buckets[bucket_index], key);
    }
    // Without a match, the values of the last place are written, and the next match overwrites them.
    constexpr unsigned kLastPlaceBit = 1U << (kPlacesPerBucket - 1);
    const auto place_index = static_cast<std::size_t>(std::countr_zero(place_bits | kLastPlaceBit));
    const Values place_values = collect_values(buckets[bucket_index].places[place_index]);
    matched_indices[match_count] = static_cast<std::uint32_t>(probe_index);
    for (const auto& [value_list, value] : std::views::zip(matched_values, place_values)) {
      value_list[match_count] = value;
    }
    match_count += static_cast<std::size_t>(place_bits != 0) & static_cast<std::size_t>(key != absent_key_);
  }

  //______________________________________________________________________________________
  // Find the matches as `find_unique_matches` does, searching the bucket of every key.
  //
  // Optimization E113: the lists are passed by value. By reference, the compiler reloaded them for every key, about 17
  // instructions per key. Evidence: research/experiments/111-filter-cost-diagnosis/.
  template <typename GetKey>
  std::size_t find_in_every_bucket(std::size_t probe_count, GetKey get_key, std::span<std::uint32_t> matched_indices,
                                   std::array<std::span<std::uint64_t>, kValueCount> matched_values) const {
    // The buckets of a whole step are requested before the first one is read, so that their cache misses overlap.
    std::array<std::size_t, kStepSize> first_buckets;  // NOLINT(cppcoreguidelines-pro-type-member-init): written below.
    const std::span<const Bucket> buckets = buckets_.get_elements();
    std::size_t match_count = 0;
    for (const std::size_t step_start : std::views::iota(std::size_t{0}, probe_count) | std::views::stride(kStepSize)) {
      const std::size_t step_size = std::min(kStepSize, probe_count - step_start);
      for (const std::size_t step_index : std::views::iota(std::size_t{0}, step_size)) {
        first_buckets[step_index] = get_first_bucket(compute_key_hash(get_key(step_start + step_index)));
        __builtin_prefetch(&buckets[first_buckets[step_index]]);
      }
      for (const std::size_t step_index : std::views::iota(std::size_t{0}, step_size)) {
        search_chain(step_start + step_index, get_key, first_buckets[step_index], matched_indices, matched_values,
                     match_count);
      }
    }
    return match_count;
  }

  //______________________________________________________________________________________
  // Find the matches as `find_unique_matches` does, searching only the keys that pass the filter of their first bucket.
  // The filters of a whole step, and then the buckets of the keys that pass, are requested before the first one is
  // read, so that their cache misses overlap.
  //
  // Optimization E113: the function stays out of line, so that the caller holds only the loop without a filter.
  // Evidence: research/experiments/113-filter-repaired/, research/experiments/120-bucket-filter-judged/.
  template <typename GetKey>
  [[gnu::noinline]] std::size_t find_behind_filters(
      std::size_t probe_count, GetKey get_key, std::span<std::uint32_t> matched_indices,
      std::array<std::span<std::uint64_t>, kValueCount> matched_values) const {
    // NOLINTBEGIN(cppcoreguidelines-pro-type-member-init): written below before they are read.
    std::array<std::size_t, kStepSize> first_buckets;
    std::array<BloomTag, kStepSize> tags;
    std::array<std::size_t, kStepSize> candidate_indices;  // The places in the step of the keys that pass the filter.
    // NOLINTEND(cppcoreguidelines-pro-type-member-init)
    const std::span<const Bucket> buckets = buckets_.get_elements();
    std::size_t match_count = 0;
    for (const std::size_t step_start : std::views::iota(std::size_t{0}, probe_count) | std::views::stride(kStepSize)) {
      const std::size_t step_size = std::min(kStepSize, probe_count - step_start);
      for (const std::size_t step_index : std::views::iota(std::size_t{0}, step_size)) {
        const KeyHash hash = compute_key_hash(get_key(step_start + step_index));
        first_buckets[step_index] = get_first_bucket(hash);
        tags[step_index] = kBloomTagTable.get_tag(hash);
        filters_.prefetch(first_buckets[step_index]);
      }
      // Collect the keys that pass, without a branch.
      std::size_t candidate_count = 0;
      for (const std::size_t step_index : std::views::iota(std::size_t{0}, step_size)) {
        candidate_indices[candidate_count] = step_index;
        candidate_count +=
            static_cast<std::size_t>(filters_.could_contain(first_buckets[step_index], tags[step_index]));
      }
      const std::span<const std::size_t> candidates = std::span{candidate_indices}.first(candidate_count);
      for (const std::size_t step_index : candidates) {
        __builtin_prefetch(&buckets[first_buckets[step_index]]);
      }
      for (const std::size_t step_index : candidates) {
        search_chain(step_start + step_index, get_key, first_buckets[step_index], matched_indices, matched_values,
                     match_count);
      }
    }
    return match_count;
  }

 public:
  //______________________________________________________________________________________
  // Return a table with the tuples of `build_side`, built by `team`, or nothing if `duplicate_keys` refuses a key or if
  // the hashes of the keys are distributed too unevenly. The table copies the tuples. Requires: no tuple has the key
  // `absent_key`.
  [[nodiscard]] static std::optional<BasicBucketTable> try_build(const BasicPartitionedBuildSide<Tuple>& build_side,
                                                                 JoinKey absent_key, DuplicateKeys duplicate_keys,
                                                                 WorkerTeam& team);

  //______________________________________________________________________________________
  // Return a key that no build tuple has.
  [[nodiscard]] JoinKey get_absent_key() const { return absent_key_; }

  //______________________________________________________________________________________
  // Find the match of each of the `probe_count` keys `get_key(0)`, `get_key(1)`, ...; write the indices of the keys
  // with a match to the start of `matched_indices`, in ascending order, and value `v` of the matches to the same places
  // of `matched_values[v]`. Return the number of matches. All lists may be overwritten behind the last match. Take the
  // path of `filter_choice`, which belongs to the calling thread, and record the outcome in it. Requires: all lists
  // have at least `probe_count` elements.
  template <typename GetKey>
  std::size_t find_unique_matches(std::size_t probe_count, GetKey get_key, std::span<std::uint32_t> matched_indices,
                                  std::array<std::span<std::uint64_t>, kValueCount> matched_values,
                                  AdaptiveFilterChoice& filter_choice) const {
    assert((matched_indices.size() >= probe_count &&
            std::ranges::all_of(matched_values, [=](auto list) { return list.size() >= probe_count; })) &&
           "find_unique_matches() needs one place per probe key in every list.");
    const std::size_t match_count = filter_choice.get_next_path() == ProbePath::kFilterFirst
                                        ? find_behind_filters(probe_count, get_key, matched_indices, matched_values)
                                        : find_in_every_bucket(probe_count, get_key, matched_indices, matched_values);
    filter_choice.record_probe(probe_count, match_count);
    return match_count;
  }
};

}  // namespace dse

#endif  // DSE_BUCKET_TABLE_H
