// Compare the plain hash join with the join that first orders the probe side by hash partition (experiment 036), over
// the unchained table with one match per key.
//
// The hardware counters of the plain join show whether its probes wait for memory. The time of the partitioned join
// contains the partitioning; the column `partitioning_ns_per_probe` states it separately, from a run of its own.
//
// Output: one CSV row per hit fraction and partition count on standard output; 0 partitions stand for the plain join.
// A row that starts with `chosen:` is the join that chooses itself (experiment 056). An unknown argument such as
// `--help` prints the options.

#include <algorithm>    // std::ranges::sort
#include <array>        // std::array
#include <chrono>       // std::chrono::steady_clock
#include <cmath>        // std::llround
#include <cstddef>      // std::size_t
#include <exception>    // std::exception
#include <iostream>     // std::cout, std::cerr, std::flush
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <stdexcept>    // std::runtime_error
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"      // dse::BenchmarkOptions
#include "hash_join.h"              // dse::hash_join
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinedTuple, dse::ProbeTuple
#include "partition_count.h"        // dse::PartitionCount
#include "partitioned_hash_join.h"  // dse::partitioned_hash_join, dse::unordered_hash_join
#include "perf_counters.h"          // dse::PerfCounterGroup, dse::PerfCounterReading
#include "unchained_hash_table.h"   // dse::UnchainedHashTable
#include "workload.h"               // dse::generate_build_tuples, dse::generate_probe_tuples

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::JoinedTuple;
using dse::PartitionCount;
using dse::PerfCounterGroup;
using dse::PerfCounterReading;
using dse::ProbeTuple;

// Represents the cost of one repetition.
struct Measurement {
  double nanoseconds{};                  // Wall-clock time.
  PerfCounterReading counter_reading{};  // Hardware events.
};

//______________________________________________________________________________________
// Return the repetition of `run` with the median time. `run` returns its result, whose release is not measured, and
// `check` receives it.
template <typename Run, typename Check>
Measurement measure(const BenchmarkOptions& options, PerfCounterGroup& counters, Run run, Check check) {
  std::vector<Measurement> measurements{};
  measurements.reserve(options.repetition_count);
  for ([[maybe_unused]] const std::size_t repetition : std::views::iota(std::size_t{0}, options.repetition_count)) {
    counters.start();
    const auto start_time = std::chrono::steady_clock::now();
    const auto result = run();
    const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start_time;
    measurements.push_back(Measurement{.nanoseconds = duration.count(), .counter_reading = counters.stop()});
    check(result);
  }
  std::ranges::sort(measurements, {}, &Measurement::nanoseconds);
  return measurements[measurements.size() / 2];
}

//______________________________________________________________________________________
// Print the rows of one hit fraction; throw if a join returns a wrong number of tuples.
void print_rows(std::ostream& output, const BenchmarkOptions& options, const dse::UnchainedHashTable& table,
                double hit_fraction, PerfCounterGroup& counters) {
  const std::vector<ProbeTuple> probe_tuples =
      dse::generate_probe_tuples({.distinct_build_key_count = options.tuple_count,
                                  .probe_count = options.probe_count,
                                  .hit_fraction = hit_fraction,
                                  .seed = options.seed + 1});
  const auto probe_count = static_cast<double>(probe_tuples.size());
  const auto expected_count = static_cast<std::size_t>(std::llround(hit_fraction * probe_count));
  const auto check_join = [expected_count](const std::vector<JoinedTuple>& joined_tuples) {
    if (joined_tuples.size() != expected_count) {
      throw std::runtime_error{"a join returned a wrong number of tuples"};
    }
  };
  const auto print_row = [&](std::size_t partition_count, double partitioning_nanoseconds, const Measurement& join) {
    output << options.tuple_count << ',' << hit_fraction << ',' << partition_count << ','
           << partitioning_nanoseconds / probe_count << ',' << join.nanoseconds / probe_count << ','
           << static_cast<double>(join.counter_reading.cycles) / probe_count << ','
           << static_cast<double>(join.counter_reading.instructions) / probe_count << ','
           << static_cast<double>(join.counter_reading.last_level_misses) / probe_count << ','
           << static_cast<double>(join.counter_reading.level1_data_misses) / probe_count << '\n'
           << std::flush;
  };

  print_row(0, 0.0, measure(options, counters, [&] { return dse::hash_join(table, probe_tuples); }, check_join));
  // Experiment 056: the join that chooses itself. Its row holds the partition count that it chose.
  const bool partitions = dse::should_partition_probe_side(table, probe_tuples);
  output << "chosen:";
  print_row(partitions ? 1024 : 0, 0.0,
            measure(options, counters, [&] { return dse::unordered_hash_join(table, probe_tuples); }, check_join));
  constexpr std::array<std::size_t, 2> kPartitionCounts{256, 1024};
  for (const std::size_t requested_count : kPartitionCounts) {
    const PartitionCount partition_count = PartitionCount::round_up(requested_count);
    const Measurement partitioning = measure(
        options, counters, [&] { return dse::partition_probe_tuples(probe_tuples, partition_count); },
        [](const auto& /*partitioned_tuples*/) {});
    const Measurement join = measure(
        options, counters, [&] { return dse::partitioned_hash_join(table, probe_tuples, partition_count); },
        check_join);
    print_row(requested_count, partitioning.nanoseconds, join);
  }
}

}  // namespace

//______________________________________________________________________________________
// Print the measurements; return 1 if a join returns a wrong result, 2 on invalid options.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  const auto parsed_options = BenchmarkOptions::parse(arguments);
  if (!parsed_options.has_value()) {
    std::cerr << BenchmarkOptions::kUsage << '\n';
    return 2;
  }
  try {
    const std::vector<BuildTuple> build_tuples = dse::generate_build_tuples(
        {.tuple_count = parsed_options->tuple_count, .multiplicity = 1, .seed = parsed_options->seed});
    const dse::UnchainedHashTable table{std::span<const BuildTuple>{build_tuples}};
    PerfCounterGroup counters{};
    std::cout << "build_tuples,hit_fraction,partitions,partitioning_ns_per_probe,join_ns_per_probe,cycles_per_probe,"
                 "instructions_per_probe,llc_misses_per_probe,l1d_misses_per_probe\n";
    for (const double hit_fraction : {0.0, 0.25, 0.5, 1.0}) {
      print_rows(std::cout, *parsed_options, table, hit_fraction, counters);
    }
  } catch (const std::exception& failure) {
    std::cerr << "error: " << failure.what() << '\n';
    return 1;
  }
  return 0;
}
