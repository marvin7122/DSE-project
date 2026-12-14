// Reproduce Figure 7 of Birler et al. analytically: the expected false-positive rate of the 16-bit per-slot Bloom
// filter for 1 to 8 tag bits per tuple, at the lowest, typical, and highest load factor of the table.
//
// The directory has `2^ceil(log2(1.125 n))` slots, so the load factor `n / slots` lies in `[1 / 2.25, 1 / 1.125)`
// = `[0.444, 0.889)` depending on `n`; the paper quotes about 0.65. The last block averages the rate over that range
// with `log2(n)` uniformly distributed, which is how a "typical" table size behaves. The paper reports 4 bits as
// optimal with a rate of 1/169.
//
// Output: CSV on standard output. The program takes no options; the model needs no workload.

#include <cmath>     // std::exp2
#include <cstddef>   // std::size_t
#include <iostream>  // std::cout
#include <ranges>    // std::views::iota

#include "bloom_filter_model.h"  // dse::compute_expected_false_positive_rate

namespace {

//______________________________________________________________________________________
// Return the false-positive rate for `tag_bit_count` averaged over load factors `1 / (1.125 * 2^u)` with `u` uniform in
// `[0, 1)`, which is the load-factor distribution of tables whose `log2(n)` is uniform; midpoint rule with 256 points.
double compute_size_averaged_false_positive_rate(std::size_t tag_bit_count) {
  constexpr std::size_t kPointCount = 256;
  double rate_sum = 0.0;
  for (const std::size_t point_index : std::views::iota(std::size_t{0}, kPointCount)) {
    // `octave_position` = how far `n` lies between two powers of two, on a log scale; the midpoint of interval `i`.
    const double octave_position = (static_cast<double>(point_index) + 0.5) / static_cast<double>(kPointCount);
    const double load_factor = 1.0 / (1.125 * std::exp2(octave_position));
    rate_sum += dse::compute_expected_false_positive_rate(tag_bit_count, load_factor);
  }
  return rate_sum / static_cast<double>(kPointCount);
}

}  // namespace

//______________________________________________________________________________________
// Print one CSV row per tag width and load factor, then one row per tag width for the size-averaged rate.
int main() {
  std::cout << "tag_bits,load_factor,false_positive_rate,one_in\n";
  for (const double load_factor : {1.0 / 2.25, 0.65, 1.0 / 1.125}) {
    for (const std::size_t tag_bit_count : std::views::iota(std::size_t{1}, std::size_t{9})) {
      const double rate = dse::compute_expected_false_positive_rate(tag_bit_count, load_factor);
      std::cout << tag_bit_count << ',' << load_factor << ',' << rate << ',' << 1.0 / rate << '\n';
    }
  }
  for (const std::size_t tag_bit_count : std::views::iota(std::size_t{1}, std::size_t{9})) {
    const double rate = compute_size_averaged_false_positive_rate(tag_bit_count);
    std::cout << tag_bit_count << ",size_averaged," << rate << ',' << 1.0 / rate << '\n';
  }
  return 0;
}
