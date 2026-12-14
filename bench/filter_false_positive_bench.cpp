// Measure the false-positive rate of the unchained table's Bloom filters and compare it with the analytic model of
// Figure 7 (Birler et al.) at the same load factor.
//
// The table sizes run from half the configured tuple count to the full count in 9 steps on a log scale, so that the
// load factor sweeps one full octave of the `2^ceil(log2(1.125 n))` sizing rule. Every probe key is absent, so every
// probe that passes the filter is a false positive.
//
// A measured rate above the model would support the hypothesis in `key_hash.h`: the paper's hash carries only 32
// bits of entropy, and the slot bits and the tag bits are both computed from them.
//
// Output: one CSV row per table size on standard output; an unknown argument such as `--help` prints the options.

#include <cmath>        // std::exp2, std::llround
#include <cstddef>      // std::size_t
#include <iostream>     // std::cout, std::cerr, std::flush
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"     // dse::BenchmarkOptions
#include "bloom_filter_model.h"    // dse::compute_expected_false_positive_rate
#include "bloom_tag.h"             // dse::kBloomTagBitCount
#include "join_tuple.h"            // dse::BuildTuple, dse::JoinKey
#include "unchained_hash_table.h"  // dse::UnchainedHashTable
#include "workload.h"              // dse::generate_build_tuples, dse::generate_probe_keys

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::JoinKey;
using dse::UnchainedHashTable;

}  // namespace

//______________________________________________________________________________________
// Print one CSV row per table size with the measured and the modelled false-positive rate.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  const auto parsed_options = BenchmarkOptions::parse(arguments);
  if (!parsed_options.has_value()) {
    std::cerr << BenchmarkOptions::kUsage << '\n';
    return 2;
  }
  const BenchmarkOptions& options = *parsed_options;

  std::cout << "tuples,slots,load_factor,measured_false_positive_rate,model_false_positive_rate\n";
  for (const std::size_t size_step : std::views::iota(std::size_t{0}, std::size_t{9})) {
    // `tuple_count` = the configured count times `2^(step / 8 - 1)`: from half the count up to the full count.
    const double size_factor = std::exp2((static_cast<double>(size_step) / 8.0) - 1.0);
    const auto tuple_count =
        static_cast<std::size_t>(std::llround(size_factor * static_cast<double>(options.tuple_count)));

    const std::vector<BuildTuple> build_tuples =
        dse::generate_build_tuples({.tuple_count = tuple_count, .multiplicity = 1, .seed = options.seed + size_step});
    const UnchainedHashTable table{build_tuples};
    const std::vector<JoinKey> absent_keys = dse::generate_probe_keys({.distinct_build_key_count = tuple_count,
                                                                       .probe_count = options.probe_count,
                                                                       .hit_fraction = 0.0,
                                                                       .seed = options.seed + 100 + size_step});

    std::size_t false_positive_count = 0;
    for (const JoinKey absent_key : absent_keys) {
      if (table.could_contain(absent_key)) {
        ++false_positive_count;
      }
    }

    const double load_factor = static_cast<double>(tuple_count) / static_cast<double>(table.get_slot_count());
    const double measured_rate = static_cast<double>(false_positive_count) / static_cast<double>(absent_keys.size());
    const double model_rate = dse::compute_expected_false_positive_rate(dse::kBloomTagBitCount, load_factor);
    std::cout << tuple_count << ',' << table.get_slot_count() << ',' << load_factor << ',' << measured_rate << ','
              << model_rate << '\n'
              << std::flush;  // So that a long run shows its progress.
  }
  return 0;
}
