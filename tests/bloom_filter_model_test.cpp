#include "bloom_filter_model.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <cmath>    // std::exp
#include <cstddef>  // std::size_t
#include <ranges>   // std::views::iota

namespace {

using dse::compute_expected_false_positive_rate;
using ::testing::DoubleNear;
using ::testing::Gt;
using ::testing::Lt;

//______________________________________________________________________________________
// Intent: an empty table (load factor 0) never lets a probe pass.
TEST(BloomFilterModel, emptyTableHasNoFalsePositives) { EXPECT_EQ(compute_expected_false_positive_rate(4, 0.0), 0.0); }

//______________________________________________________________________________________
// Intent: with 16-bit tags every tag sets all bits, so a probe passes exactly when its slot is not empty:
// `P(Poisson(λ) >= 1) = 1 - e^-λ`.
TEST(BloomFilterModel, fullWidthTagsPassEveryNonEmptySlot) {
  EXPECT_THAT(compute_expected_false_positive_rate(16, 0.65), DoubleNear(1.0 - std::exp(-0.65), 1e-12));
}

//______________________________________________________________________________________
// Intent: a 1-bit tag in a slot with one tuple passes with probability 1/16, so at a small load factor the rate is
// close to `λ / 16` (one tuple per non-empty slot dominates).
TEST(BloomFilterModel, oneBitTagsMatchSingleTupleLimit) {
  constexpr double kLoadFactor = 0.001;
  EXPECT_THAT(compute_expected_false_positive_rate(1, kLoadFactor), DoubleNear(kLoadFactor / 16.0, 1e-6));
}

//______________________________________________________________________________________
// Intent: at the paper's load factor of 0.65, 4 tag bits give a lower rate than 3 or 5 bits (Figure 7's optimum).
TEST(BloomFilterModel, fourBitsAreOptimalAtPaperLoadFactor) {
  const double four_bit_rate = compute_expected_false_positive_rate(4, 0.65);
  EXPECT_THAT(four_bit_rate, Lt(compute_expected_false_positive_rate(3, 0.65)));
  EXPECT_THAT(four_bit_rate, Lt(compute_expected_false_positive_rate(5, 0.65)));
}

//______________________________________________________________________________________
// Intent: more tuples per slot never lower the rate, since a filter only gains bits.
TEST(BloomFilterModel, rateGrowsWithLoadFactor) {
  double previous_rate = 0.0;
  for (const std::size_t load_tenths : std::views::iota(std::size_t{1}, std::size_t{21})) {
    const double load_factor = static_cast<double>(load_tenths) / 10.0;
    const double rate = compute_expected_false_positive_rate(4, load_factor);
    EXPECT_THAT(rate, Gt(previous_rate)) << "load factor " << load_factor;
    previous_rate = rate;
  }
}

}  // namespace
