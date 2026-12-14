// Reproduce Figure 5 of Birler et al.: the time per probe as the share of probes that find a join partner (the
// selectivity, here `hit_fraction`) grows from 0 to 1, for the chained and the unchained table, each with and
// without its Bloom filter. The Robin Hood table, which has no filter, is an addition to the figure.
//
// Every build key occurs once (multiplicity 1). A probe without a partner still reads its directory slot; with the
// filter, the unchained table usually stops there, while without the filter, it also reads the tuples of the slot
// whenever the slot is not empty. The paper expects the filter to help for selective joins (few hits) and to cost
// little for non-selective ones.
//
// Output: one CSV row per hit fraction and table on standard output; an unknown argument such as `--help` prints
// the options.

#include <cstddef>      // std::size_t
#include <iostream>     // std::cout, std::cerr, std::flush
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"      // dse::BenchmarkOptions
#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinKey
#include "perf_counters.h"          // dse::PerfCounterGroup
#include "probe_measurement.h"      // dse::measure_probes, dse::write_csv_fields
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable
#include "workload.h"               // dse::generate_build_tuples, dse::generate_probe_keys

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinKey;
using dse::PerfCounterGroup;
using dse::ProbeMeasurement;
using dse::RobinHoodHashTable;
using dse::UnchainedHashTable;

}  // namespace

//______________________________________________________________________________________
// Print one CSV row per hit fraction from 0 to 1 in steps of 0.1 and per table; return 1 if the tables disagree on a
// match count.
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
  PerfCounterGroup counters{};
  if (!counters.has_counters()) {
    std::cerr << "warning: hardware counters unavailable (see /proc/sys/kernel/perf_event_paranoid); "
                 "counter columns are 0\n";
  }

  // The tables do not depend on the hit fraction, so both are built once.
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = options.tuple_count, .multiplicity = 1, .seed = options.seed});
  const ChainedHashTable chained_table{build_tuples};
  const UnchainedHashTable unchained_table{build_tuples};
  const RobinHoodHashTable robin_hood_table{build_tuples};

  std::cout << "hit_fraction,table," << dse::kProbeMeasurementCsvHeader << '\n';
  for (const std::size_t hit_tenths : std::views::iota(std::size_t{0}, std::size_t{11})) {
    const double hit_fraction = static_cast<double>(hit_tenths) / 10.0;
    const std::vector<JoinKey> probe_keys = dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count,
                                                                      .probe_count = options.probe_count,
                                                                      .hit_fraction = hit_fraction,
                                                                      .seed = options.seed + 1 + hit_tenths});

    const ProbeMeasurement chained_measurement =
        dse::measure_probes(probe_keys, options.repetition_count, counters,
                            [&chained_table](JoinKey probe_key) { return chained_table.count_matches(probe_key); });
    const ProbeMeasurement unfiltered_chained_measurement = dse::measure_probes(
        probe_keys, options.repetition_count, counters,
        [&chained_table](JoinKey probe_key) { return chained_table.count_matches_without_filter(probe_key); });
    const ProbeMeasurement unchained_measurement =
        dse::measure_probes(probe_keys, options.repetition_count, counters,
                            [&unchained_table](JoinKey probe_key) { return unchained_table.count_matches(probe_key); });
    const ProbeMeasurement unfiltered_unchained_measurement = dse::measure_probes(
        probe_keys, options.repetition_count, counters,
        [&unchained_table](JoinKey probe_key) { return unchained_table.count_matches_without_filter(probe_key); });

    const ProbeMeasurement robin_hood_measurement = dse::measure_probes(
        probe_keys, options.repetition_count, counters,
        [&robin_hood_table](JoinKey probe_key) { return robin_hood_table.count_matches(probe_key); });

    std::cout << hit_fraction << ",chained,";
    dse::write_csv_fields(std::cout, chained_measurement);
    std::cout << '\n' << hit_fraction << ",chained_without_filter,";
    dse::write_csv_fields(std::cout, unfiltered_chained_measurement);
    std::cout << '\n' << hit_fraction << ",unchained,";
    dse::write_csv_fields(std::cout, unchained_measurement);
    std::cout << '\n' << hit_fraction << ",unchained_without_filter,";
    dse::write_csv_fields(std::cout, unfiltered_unchained_measurement);
    std::cout << '\n' << hit_fraction << ",robin_hood,";
    dse::write_csv_fields(std::cout, robin_hood_measurement);
    std::cout << '\n' << std::flush;  // So that a long run shows its progress.

    // All five variants must find the same partners; a difference is a bug, not a measurement.
    const double expected_matches_per_probe = chained_measurement.matches_per_probe;
    if (unfiltered_chained_measurement.matches_per_probe != expected_matches_per_probe ||
        unchained_measurement.matches_per_probe != expected_matches_per_probe ||
        unfiltered_unchained_measurement.matches_per_probe != expected_matches_per_probe ||
        robin_hood_measurement.matches_per_probe != expected_matches_per_probe) {
      std::cerr << "error: the tables disagree at hit fraction " << hit_fraction << '\n';
      return 1;
    }
  }
  return 0;
}
