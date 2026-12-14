#include "uninitialized_array.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <algorithm>  // std::ranges::copy
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint64_t
#include <numeric>    // std::iota
#include <utility>    // std::move
#include <vector>     // std::vector

namespace {

using dse::UninitializedArray;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;

//______________________________________________________________________________________
// Intent: the array has the requested size, and a move hands over the written elements at the same address, which the
// directory of `UnchainedHashTable` relies on.
TEST(UninitializedArray, keepsWrittenElementsAtTheirAddressAfterMove) {
  constexpr std::size_t kElementCount = 1'000;
  std::vector<std::uint64_t> expected_elements(kElementCount);
  std::iota(expected_elements.begin(), expected_elements.end(), std::uint64_t{0});

  UninitializedArray<std::uint64_t> original_array{kElementCount};
  std::ranges::copy(expected_elements, original_array.get_elements().begin());
  const std::uint64_t* const original_address = original_array.get_elements().data();

  const UninitializedArray<std::uint64_t> moved_array{std::move(original_array)};
  EXPECT_EQ(moved_array.get_elements().data(), original_address);
  EXPECT_THAT(moved_array.get_elements(), ElementsAreArray(expected_elements));
}

//______________________________________________________________________________________
// Intent: an empty build side needs an array without elements.
TEST(UninitializedArray, holdsNoElementsForCountZero) {
  const UninitializedArray<std::uint64_t> array{0};
  EXPECT_THAT(array.get_elements(), IsEmpty());
}

}  // namespace
