#include "bloom_filter_model.h"

#include <array>    // std::array
#include <cassert>  // assert
#include <cmath>    // std::exp
#include <cstddef>  // std::size_t
#include <ranges>   // std::views::iota

namespace dse {

namespace {

constexpr std::size_t kFilterBitCount = 16;         // The width of the per-slot Bloom filter.
constexpr std::size_t kLargestSlotTupleCount = 64;  // The Poisson sum stops after this many tuples in one slot.

//______________________________________________________________________________________
// Return the binomial coefficient `C(n, k)` as a `double`, so that the probabilities need no integer overflow checks;
// `C(n, k) = 0` for `k > n`.
double binomial_coefficient(std::size_t n, std::size_t k) {
  if (k > n) {
    return 0.0;
  }
  double coefficient = 1.0;
  // `C(n, k) = prod_{i = 1..k} (n - k + i) / i`; every partial product is itself a binomial coefficient, so the
  // value stays exact for the small arguments used here.
  for (const std::size_t factor_index : std::views::iota(std::size_t{1}, k + 1)) {
    coefficient = coefficient * static_cast<double>(n - k + factor_index) / static_cast<double>(factor_index);
  }
  return coefficient;
}

}  // namespace

//______________________________________________________________________________________
// A swapped call does not compile: `-Wconversion -Werror` rejects the implicit `double` to `std::size_t` conversion.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
double compute_expected_false_positive_rate(std::size_t tag_bit_count, double load_factor) {
  assert((tag_bit_count >= 1 && tag_bit_count <= kFilterBitCount) &&
         "compute_expected_false_positive_rate() got a tag width outside 1 to 16 bits.");
  assert((load_factor >= 0.0 && load_factor <= 2.0) &&
         "compute_expected_false_positive_rate() got a load factor outside [0, 2], where the Poisson cut is unsafe.");

  const double tag_count = binomial_coefficient(kFilterBitCount, tag_bit_count);  // `C(16, k)` distinct tags.

  // `popcount_probabilities[b]` = probability that the filter has `b` set bits after the tuples added so far;
  // before the first tuple the filter is empty, so all mass sits at `b = 0`.
  std::array<double, kFilterBitCount + 1> popcount_probabilities{};
  popcount_probabilities[0] = 1.0;

  // `poisson_probability` = `P(slot holds tuple_count tuples) = e^-λ λ^n / n!`, updated by one factor per step.
  double poisson_probability = std::exp(-load_factor);
  double false_positive_rate = 0.0;

  for (const std::size_t slot_tuple_count : std::views::iota(std::size_t{1}, kLargestSlotTupleCount + 1)) {
    // Add one more tag: from `b` set bits, an overlap of `j` bits leads to `b + k - j` set bits.
    std::array<double, kFilterBitCount + 1> next_popcount_probabilities{};
    for (const std::size_t set_bit_count : std::views::iota(std::size_t{0}, kFilterBitCount + 1)) {
      for (const std::size_t overlap_bit_count : std::views::iota(std::size_t{0}, tag_bit_count + 1)) {
        const double overlap_probability =
            binomial_coefficient(set_bit_count, overlap_bit_count) *
            binomial_coefficient(kFilterBitCount - set_bit_count, tag_bit_count - overlap_bit_count) / tag_count;
        if (overlap_probability == 0.0) {
          continue;  // Impossible overlap; skipping it also avoids indexing behind the 16 bits.
        }
        const std::size_t next_set_bit_count = set_bit_count + tag_bit_count - overlap_bit_count;
        next_popcount_probabilities.at(next_set_bit_count) +=
            popcount_probabilities.at(set_bit_count) * overlap_probability;
      }
    }
    popcount_probabilities = next_popcount_probabilities;

    // Weight the pass probability of a filter with this many tuples by the Poisson probability of this many tuples.
    poisson_probability = poisson_probability * load_factor / static_cast<double>(slot_tuple_count);
    double pass_probability = 0.0;  // = P(random tag ⊆ filter | the slot holds `slot_tuple_count` tuples).
    for (const std::size_t set_bit_count : std::views::iota(std::size_t{0}, kFilterBitCount + 1)) {
      pass_probability +=
          popcount_probabilities.at(set_bit_count) * binomial_coefficient(set_bit_count, tag_bit_count) / tag_count;
    }
    false_positive_rate += poisson_probability * pass_probability;
  }
  return false_positive_rate;
}

}  // namespace dse
