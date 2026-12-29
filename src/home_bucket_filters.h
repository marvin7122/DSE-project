#ifndef DSE_HOME_BUCKET_FILTERS_H
#define DSE_HOME_BUCKET_FILTERS_H

#include <algorithm>  // std::ranges::fill
#include <cassert>    // assert
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint16_t
#include <span>       // std::span

#include "bloom_tag.h"            // dse::BloomTag
#include "uninitialized_array.h"  // dse::UninitializedArray

namespace dse {

// Represents one 16-bit Bloom filter per bucket of a bucket table, over the keys whose search starts at the bucket. A
// key that is not in the filter of its first bucket is not in the table, so its search reads no bucket. A key that did
// not fit into its first bucket is in the filter of that bucket, not in the one of the bucket that holds it.
//
// The tags are the ones of the directory of the unchained table, 4 of 16 bits, from hash bits that the bucket index
// does not use. With the 1 to 3 keys per filter of a bucket table, 3 bits per key would give the fewest false
// positives, but only 0.6 to 1.5 percentage points fewer, and the table of these tags exists.
//
// Source: Birler et al., Section 3.2 and Figure 6. Evidence: research/experiments/108-bucket-table-filter/.
class HomeBucketFilters {
 private:
  // Represents the filter of one bucket. Only the tags of keys set bits.
  class Filter {
   private:
    std::uint16_t tag_bits_{0};  // The bitwise OR of the tags of the keys; 0 means that there is no key.

   public:
    //______________________________________________________________________________________
    // Add the key with `tag`.
    void add(BloomTag tag) { tag_bits_ = static_cast<std::uint16_t>(tag_bits_ | tag.bits); }

    //______________________________________________________________________________________
    // Return whether a key with `tag` may have been added.
    [[nodiscard]] bool could_contain(BloomTag tag) const { return (tag.bits & ~tag_bits_) == 0; }
  };

  UninitializedArray<Filter> filters_;  // One per bucket; `clear` writes them before the first use.

  //______________________________________________________________________________________
  // Return the filters for writing.
  [[nodiscard]] std::span<Filter> view_filters() { return filters_.get_elements(); }

  //______________________________________________________________________________________
  // Return the filters for reading.
  [[nodiscard]] std::span<const Filter> view_filters() const { return filters_.get_elements(); }

 public:
  //______________________________________________________________________________________
  // Construct the filters of `bucket_count` buckets, which are not written yet.
  explicit HomeBucketFilters(std::size_t bucket_count) : filters_{bucket_count} {}

  //______________________________________________________________________________________
  // Remove all keys from the filters of the `bucket_count` buckets from `first_bucket`.
  void clear(std::size_t first_bucket, std::size_t bucket_count) {
    assert(first_bucket + bucket_count <= view_filters().size() && "clear() got buckets behind the last one.");
    std::ranges::fill(view_filters().subspan(first_bucket, bucket_count), Filter{});
  }

  //______________________________________________________________________________________
  // Add the key with `tag` whose search starts at bucket `home_bucket`.
  void add(std::size_t home_bucket, BloomTag tag) {
    assert(home_bucket < view_filters().size() && "add() got a bucket behind the last one.");
    view_filters()[home_bucket].add(tag);
  }

  //______________________________________________________________________________________
  // Ask for the filter of bucket `home_bucket` to be read into the cache.
  void prefetch(std::size_t home_bucket) const { __builtin_prefetch(&view_filters()[home_bucket]); }

  //______________________________________________________________________________________
  // Return whether a key with `tag` whose search starts at bucket `home_bucket` may be in the table.
  [[nodiscard]] bool could_contain(std::size_t home_bucket, BloomTag tag) const {
    assert(home_bucket < view_filters().size() && "could_contain() got a bucket behind the last one.");
    return view_filters()[home_bucket].could_contain(tag);
  }
};

}  // namespace dse

#endif  // DSE_HOME_BUCKET_FILTERS_H
