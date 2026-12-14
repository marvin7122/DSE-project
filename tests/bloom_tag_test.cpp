#include "bloom_tag.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <bit>            // std::popcount
#include <cstddef>        // std::size_t
#include <ranges>         // std::views::iota
#include <unordered_set>  // std::unordered_set

namespace {

using dse::kBloomTagTable;
using dse::kBloomTagTableSize;
using dse::kDistinctBloomTagCount;

//______________________________________________________________________________________
// Intent: every table entry, padding included, has exactly 4 set bits, so that every tag rejects empty slots.
TEST(BloomTagTable, everyTagHasFourSetBits) {
  for (const std::size_t tag_index : std::views::iota(std::size_t{0}, kBloomTagTableSize)) {
    EXPECT_EQ(std::popcount(kBloomTagTable.get_tag_at(tag_index).bits), 4) << "tag index " << tag_index;
  }
}

//______________________________________________________________________________________
// Intent: the first 1820 entries are all `16 choose 4` distinct tags, and the padding adds no new tag.
TEST(BloomTagTable, holdsEveryDistinctTagOnce) {
  std::unordered_set<std::uint16_t> distinct_tags{};
  for (const std::size_t tag_index : std::views::iota(std::size_t{0}, kDistinctBloomTagCount)) {
    distinct_tags.insert(kBloomTagTable.get_tag_at(tag_index).bits);
  }
  EXPECT_EQ(distinct_tags.size(), kDistinctBloomTagCount);

  for (const std::size_t tag_index : std::views::iota(kDistinctBloomTagCount, kBloomTagTableSize)) {
    distinct_tags.insert(kBloomTagTable.get_tag_at(tag_index).bits);
  }
  EXPECT_EQ(distinct_tags.size(), kDistinctBloomTagCount);
}

}  // namespace
