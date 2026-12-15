// Compare the optimized unchained table with the paper variant (`PaperUnchainedHashTable`): same layout, same
// hashes and filters, but the paper build and collection (stored hashes, no prefetch, 4 KiB chunks, no
// non-temporal stores) and a pipelined batched probe. This measures what the optimizations of this project add
// on top of Birler et al., and what pipelining adds on top of both.
//
// Output: one `metric,optimized_ns,paper_ns,paper_batched_ns` line per workload on standard output; the batched
// column is empty for build rows. An unknown argument such as `--help` prints the options. The program returns 1
// if the two tables disagree on a match count, so that a broken variant cannot report a time.

#include <algorithm>    // std::ranges::sort
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <iostream>     // std::cout, std::cerr
#include <numeric>      // std::accumulate
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"     // dse::BenchmarkOptions
#include "join_tuple.h"            // dse::BuildTuple, dse::JoinKey
#include "perf_counters.h"         // dse::PerfCounterGroup
#include "probe_measurement.h"     // dse::measure_probes
#include "unchained_hash_table.h"  // dse::PaperUnchainedHashTable, dse::UnchainedHashTable
#include "workload.h"              // dse::generate_build_tuples, dse::generate_probe_keys

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::JoinKey;
using dse::PaperUnchainedHashTable;
using dse::PerfCounterGroup;
using dse::UnchainedHashTable;

//______________________________________________________________________________________
// Return the median wall-clock time in nanoseconds per tuple of building `Table` from `build_tuples`,
// over `repetition_count` builds.
template <typename Table>
double measure_median_build_nanoseconds_per_tuple(const std::vector<BuildTuple>& build_tuples,
                                                  std::size_t repetition_count) {
  std::vector<double> build_nanoseconds_per_tuple{};
  for ([[maybe_unused]] const std::size_t repetition_index : std::views::iota(std::size_t{0}, repetition_count)) {
    const auto start_time = std::chrono::steady_clock::now();
    const Table table{build_tuples};
    const std::chrono::duration<double, std::nano> elapsed_time = std::chrono::steady_clock::now() - start_time;
    build_nanoseconds_per_tuple.push_back(elapsed_time.count() / static_cast<double>(build_tuples.size()));
  }
  std::ranges::sort(build_nanoseconds_per_tuple);
  if (build_nanoseconds_per_tuple.empty()) {
    return 0.0;  // Unreachable: the options reject a repetition count of 0.
  }
  return build_nanoseconds_per_tuple[build_nanoseconds_per_tuple.size() / 2];
}

//______________________________________________________________________________________
// Return the median wall-clock time in nanoseconds per probe of probing `table` with every key of `probe_keys`
// through its pipelined batched probe, over `repetition_count` repetitions; add the total match count to
// `total_match_count`, so that the compiler cannot drop the probes.
template <typename Table>
double measure_median_batched_nanoseconds_per_probe(const Table& table, const std::vector<JoinKey>& probe_keys,
                                                    std::size_t repetition_count, std::size_t& total_match_count) {
  std::vector<double> probe_nanoseconds{};
  for ([[maybe_unused]] const std::size_t repetition_index : std::views::iota(std::size_t{0}, repetition_count)) {
    const auto start_time = std::chrono::steady_clock::now();
    const std::vector<std::size_t> match_counts = table.count_matches_batched(probe_keys);
    const std::chrono::duration<double, std::nano> elapsed_time = std::chrono::steady_clock::now() - start_time;
    total_match_count += std::accumulate(match_counts.begin(), match_counts.end(), std::size_t{0});
    probe_nanoseconds.push_back(elapsed_time.count() / static_cast<double>(probe_keys.size()));
  }
  std::ranges::sort(probe_nanoseconds);
  if (probe_nanoseconds.empty()) {
    return 0.0;  // Unreachable: the options reject a repetition count of 0.
  }
  return probe_nanoseconds[probe_nanoseconds.size() / 2];
}

//______________________________________________________________________________________
// Print one comparison row for the probe workload `metric`: the per-probe times of the optimized table, of the
// paper table probed one key at a time, and of the paper table probed as a pipeline. Return false if the two
// tables disagree on the number of matches per probe.
bool print_probe_row(std::string_view metric, const UnchainedHashTable& optimized_table,
                     const PaperUnchainedHashTable& paper_table, const std::vector<JoinKey>& probe_keys,
                     double expected_matches_per_probe, std::size_t repetition_count, PerfCounterGroup& counters) {
  const auto measure_scalar = [&counters, repetition_count, &probe_keys](const auto& table) {
    return dse::measure_probes(probe_keys, repetition_count, counters,
                               [&table](JoinKey probe_key) { return table.count_matches(probe_key); });
  };
  const dse::ProbeMeasurement optimized_measurement = measure_scalar(optimized_table);
  const dse::ProbeMeasurement paper_measurement = measure_scalar(paper_table);
  if (optimized_measurement.matches_per_probe != expected_matches_per_probe ||
      paper_measurement.matches_per_probe != expected_matches_per_probe) {
    std::cerr << "error: " << metric << " found unexpected matches per probe\n";
    return false;
  }
  std::size_t batched_match_count = 0;
  const double paper_batched_nanoseconds =
      measure_median_batched_nanoseconds_per_probe(paper_table, probe_keys, repetition_count, batched_match_count);
  const double expected_batched_matches =
      expected_matches_per_probe * static_cast<double>(probe_keys.size()) * static_cast<double>(repetition_count);
  if (static_cast<double>(batched_match_count) != expected_batched_matches) {
    std::cerr << "error: " << metric << " batched probe found unexpected matches\n";
    return false;
  }
  std::cout << metric << ',' << optimized_measurement.nanoseconds_per_probe << ','
            << paper_measurement.nanoseconds_per_probe << ',' << paper_batched_nanoseconds << '\n';
  return true;
}

}  // namespace

//______________________________________________________________________________________
// Print the comparison rows; return 1 on a wrong match count, 2 on invalid options.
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
  constexpr std::size_t kHighMultiplicity = 8;

  const std::vector<BuildTuple> unique_build_tuples =
      dse::generate_build_tuples({.tuple_count = options.tuple_count, .multiplicity = 1, .seed = options.seed});
  const std::vector<BuildTuple> duplicate_build_tuples = dse::generate_build_tuples(
      {.tuple_count = options.tuple_count, .multiplicity = kHighMultiplicity, .seed = options.seed + 4});

  std::cout << "metric,optimized_ns,paper_ns,paper_batched_ns\n";
  std::cout << "build_ns_per_tuple,"
            << measure_median_build_nanoseconds_per_tuple<UnchainedHashTable>(unique_build_tuples,
                                                                              options.repetition_count)
            << ','
            << measure_median_build_nanoseconds_per_tuple<PaperUnchainedHashTable>(unique_build_tuples,
                                                                                   options.repetition_count)
            << ",\n";

  const UnchainedHashTable optimized_unique_table{unique_build_tuples};
  const PaperUnchainedHashTable paper_unique_table{unique_build_tuples};
  const UnchainedHashTable optimized_duplicate_table{duplicate_build_tuples};
  const PaperUnchainedHashTable paper_duplicate_table{duplicate_build_tuples};

  const std::vector<JoinKey> miss_keys = dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count,
                                                                   .probe_count = options.probe_count,
                                                                   .hit_fraction = 0.0,
                                                                   .seed = options.seed + 1});
  const std::vector<JoinKey> hit_keys = dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count,
                                                                  .probe_count = options.probe_count,
                                                                  .hit_fraction = 1.0,
                                                                  .seed = options.seed + 3});
  const std::vector<JoinKey> duplicate_keys =
      dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count / kHighMultiplicity,
                                .probe_count = options.probe_count,
                                .hit_fraction = 1.0,
                                .seed = options.seed + 5});

  if (!print_probe_row("probe_miss_ns", optimized_unique_table, paper_unique_table, miss_keys, 0.0,
                       options.repetition_count, counters)) {
    return 1;
  }
  if (!print_probe_row("probe_hit_m1_ns", optimized_unique_table, paper_unique_table, hit_keys, 1.0,
                       options.repetition_count, counters)) {
    return 1;
  }
  if (!print_probe_row("probe_hit_m8_ns", optimized_duplicate_table, paper_duplicate_table, duplicate_keys,
                       static_cast<double>(kHighMultiplicity), options.repetition_count, counters)) {
    return 1;
  }
  return 0;
}
