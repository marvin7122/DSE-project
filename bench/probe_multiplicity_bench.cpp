// Reproduce Figure 3 of Birler et al.: the time per probe as the number of build tuples per key (the multiplicity)
// grows from 1 to 16, for the chained, the unchained and the Robin Hood hash table.
// The paper shows only the first two in this figure.
//
// Every probe finds a partner, so a probe with multiplicity `m` produces `m` matches. The chained table reaches each
// match through a dependent load of the next link, which is a cache miss once the table exceeds the caches; the
// unchained table scans `m` adjacent tuples. The paper expects the chained time to grow faster with `m`.
//
// Output: one CSV row per multiplicity and table on standard output; an unknown argument such as `--help` prints
// the options. Build times are single runs, not medians; the build benchmark (Figure 12) measures builds properly.

#include <chrono>       // std::chrono::steady_clock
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

//______________________________________________________________________________________
// Return the wall-clock time in nanoseconds per tuple since `start_time`, so that build costs can be compared per
// tuple across table sizes.
double get_nanoseconds_per_tuple_since(std::chrono::steady_clock::time_point start_time, std::size_t tuple_count) {
  const std::chrono::duration<double, std::nano> elapsed_time = std::chrono::steady_clock::now() - start_time;
  return elapsed_time.count() / static_cast<double>(tuple_count);
}

}  // namespace

//______________________________________________________________________________________
// Print one CSV row per multiplicity from 1 to 16 and per table; return 1 if the tables disagree on a match count.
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

  std::cout << "multiplicity,table,build_ns_per_tuple," << dse::kProbeMeasurementCsvHeader << '\n';
  for (const std::size_t multiplicity : std::views::iota(std::size_t{1}, std::size_t{17})) {
    if (options.tuple_count % multiplicity != 0) {
      std::cerr << "skipping multiplicity " << multiplicity << ": " << options.tuple_count
                << " tuples are not divisible by it\n";
      continue;
    }
    const std::vector<BuildTuple> build_tuples = dse::generate_build_tuples(
        {.tuple_count = options.tuple_count, .multiplicity = multiplicity, .seed = options.seed});
    const std::vector<JoinKey> probe_keys =
        dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count / multiplicity,
                                  .probe_count = options.probe_count,
                                  .hit_fraction = 1.0,
                                  .seed = options.seed + 1});

    // Chained: built by inserting the tuples one by one, sized for the final tuple count.
    const auto chained_build_start_time = std::chrono::steady_clock::now();
    const ChainedHashTable chained_table{build_tuples};
    const double chained_build_nanoseconds =
        get_nanoseconds_per_tuple_since(chained_build_start_time, options.tuple_count);
    const ProbeMeasurement chained_measurement =
        dse::measure_probes(probe_keys, options.repetition_count, counters,
                            [&chained_table](JoinKey probe_key) { return chained_table.count_matches(probe_key); });

    // Unchained: built in one step from all tuples.
    const auto unchained_build_start_time = std::chrono::steady_clock::now();
    const UnchainedHashTable unchained_table{build_tuples};
    const double unchained_build_nanoseconds =
        get_nanoseconds_per_tuple_since(unchained_build_start_time, options.tuple_count);
    const ProbeMeasurement unchained_measurement =
        dse::measure_probes(probe_keys, options.repetition_count, counters,
                            [&unchained_table](JoinKey probe_key) { return unchained_table.count_matches(probe_key); });

    // Robin Hood: built by inserting the tuples one by one into slots for the final tuple count.
    const auto robin_hood_build_start_time = std::chrono::steady_clock::now();
    const RobinHoodHashTable robin_hood_table{build_tuples};
    const double robin_hood_build_nanoseconds =
        get_nanoseconds_per_tuple_since(robin_hood_build_start_time, options.tuple_count);
    const ProbeMeasurement robin_hood_measurement = dse::measure_probes(
        probe_keys, options.repetition_count, counters,
        [&robin_hood_table](JoinKey probe_key) { return robin_hood_table.count_matches(probe_key); });

    std::cout << multiplicity << ",chained," << chained_build_nanoseconds << ',';
    dse::write_csv_fields(std::cout, chained_measurement);
    std::cout << '\n' << multiplicity << ",unchained," << unchained_build_nanoseconds << ',';
    dse::write_csv_fields(std::cout, unchained_measurement);
    std::cout << '\n' << multiplicity << ",robin_hood," << robin_hood_build_nanoseconds << ',';
    dse::write_csv_fields(std::cout, robin_hood_measurement);
    std::cout << '\n' << std::flush;  // So that a long run shows its progress.

    if (chained_measurement.matches_per_probe != unchained_measurement.matches_per_probe ||
        robin_hood_measurement.matches_per_probe != unchained_measurement.matches_per_probe) {
      std::cerr << "error: the tables disagree at multiplicity " << multiplicity << '\n';
      return 1;
    }
  }
  return 0;
}
