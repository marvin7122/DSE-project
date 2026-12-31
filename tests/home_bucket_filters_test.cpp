#include "home_bucket_filters.h"  // dse::HomeBucketFilters

#include <gtest/gtest.h>  // TEST

#include <cstddef>  // std::size_t
#include <ranges>   // std::views::iota

#include "bloom_tag.h"  // dse::kBloomTagTable, dse::kBloomTagTableSize

namespace {

using dse::HomeBucketFilters;
using dse::kBloomTagTable;
using dse::kBloomTagTableSize;

//______________________________________________________________________________________
// Intent: a filter without keys, as of an empty build side or partition, lets no key pass.
TEST(HomeBucketFilters, passesNoKeyWhenEmpty) {
  HomeBucketFilters filters{4};
  filters.clear(0, 4);
  for (const std::size_t tag_index : std::views::iota(std::size_t{0}, kBloomTagTableSize)) {
    EXPECT_FALSE(filters.could_contain(3, kBloomTagTable.get_tag_at(tag_index))) << "tag index " << tag_index;
  }
}

//______________________________________________________________________________________
// Intent: every added key passes the filter of its bucket, however many keys the filter holds, and clearing some
// buckets leaves the keys of the others.
TEST(HomeBucketFilters, passesEveryAddedKey) {
  HomeBucketFilters filters{4};
  filters.clear(0, 4);
  for (const std::size_t tag_index : std::views::iota(std::size_t{0}, kBloomTagTableSize)) {
    filters.add(tag_index % 4, kBloomTagTable.get_tag_at(tag_index));
  }
  filters.clear(0, 2);
  for (const std::size_t tag_index : std::views::iota(std::size_t{0}, kBloomTagTableSize)) {
    if (tag_index % 4 >= 2) {
      EXPECT_TRUE(filters.could_contain(tag_index % 4, kBloomTagTable.get_tag_at(tag_index))) << tag_index;
    } else {
      EXPECT_FALSE(filters.could_contain(tag_index % 4, kBloomTagTable.get_tag_at(tag_index))) << tag_index;
    }
  }
}

}  // namespace
