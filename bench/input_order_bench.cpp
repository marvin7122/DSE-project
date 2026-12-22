// Measure how the arrival order of the build side changes builds and probes (experiment 032).
//
// The same tuples arrive shuffled, sorted by key, or grouped by key, for four key distributions. A chained table keeps
// tuples where they arrive, so input that is clustered by key places a chain in adjacent memory; the unchained table
// always stores the tuples of a slot contiguously. The column `largest_partition_tuple_count` shows whether a frequent
// key fills one partition, which only one worker of the parallel build can process.
//
// Single-threaded work runs on CPU 2, and worker `w` of the parallel builds on CPU `w`, as in `kpi_bench`. All builds
// reuse memory that the process already holds, as in `build_throughput_bench`.
//
// Output: one CSV row per distribution, order and build variant on standard output; an unknown argument such as
// `--help` prints the options. The program exits with 1 if two variants disagree on the number of matches.

#include <malloc.h>  // mallopt, M_ARENA_MAX, M_MMAP_MAX, M_TRIM_THRESHOLD

#include <algorithm>    // std::max, std::ranges::max, std::ranges::sort
#include <array>        // std::array
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <exception>    // std::exception
#include <iostream>     // std::cout, std::cerr, std::flush
#include <limits>       // std::numeric_limits
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <stdexcept>    // std::runtime_error
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"       // dse::BenchmarkOptions
#include "chained_hash_table.h"      // dse::ChainedHashTable
#include "join_tuple.h"              // dse::BuildTuple, dse::JoinKey
#include "key_hash.h"                // dse::compute_key_hash
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::PartitionedBuildSide
#include "perf_counters.h"           // dse::PerfCounterGroup
#include "probe_measurement.h"       // dse::measure_probes, dse::write_csv_fields
#include "robin_hood_hash_table.h"   // dse::RobinHoodHashTable
#include "thread_pinning.h"          // dse::pin_calling_thread
#include "unchained_hash_table.h"    // dse::UnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam
#include "workload.h"                // dse::arrange_build_tuples and the generators

namespace {

using dse::BenchmarkOptions;
using dse::BuildInputOrder;
using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinKey;
using dse::PartitionCount;
using dse::PartitionedBuildSide;
using dse::PerfCounterGroup;
using dse::ProbeMeasurement;
using dse::RobinHoodHashTable;
using dse::UnchainedHashTable;
using dse::WorkerTeam;

constexpr std::size_t kSerialCpuIndex = 2;  // The CPU of all single-threaded work.
// The Robin Hood table is measured only if no key has more tuples than this. It stores equal keys in adjacent slots, so
// inserting `m` tuples of one key takes about `m * m / 2` steps: 30 s for one build of 720'720 tuples with Zipf
// exponent 1.5 (`research/experiments/031-skew-workloads/partial_uncapped_720720.csv`).
constexpr std::size_t kMaxRobinHoodKeyTupleCount = 10'000;
constexpr std::size_t kParallelWorkerCount = 8;  // The workers of the parallel builds; one L3 cache on the server.

// Represents one key distribution of the build side.
struct KeyDistribution {
  std::string_view distribution_name{};             // The value of the CSV column `distribution`.
  std::size_t distinct_key_count{};                 // Number of distinct keys.
  std::vector<BuildTuple> shuffled_build_tuples{};  // The build side in random order.
};

// Represents one input order together with its name in the CSV output.
struct NamedInputOrder {
  std::string_view order_name{};  // The value of the CSV column `input_order`.
  BuildInputOrder input_order{};  // The order of the build tuples.
};

// Represents the part of a CSV row that all build variants of one build side share.
struct BuildSideDescription {
  std::string_view distribution_name{};         // The key distribution.
  std::string_view order_name{};                // The input order.
  std::size_t tuple_count{};                    // Number of build tuples.
  std::size_t largest_partition_tuple_count{};  // Tuples in the largest partition of the parallel build.
};

//______________________________________________________________________________________
// Make every allocation come from memory that the process keeps after a release, so that no build pays for new pages.
void keep_released_memory() {
  mallopt(M_ARENA_MAX, 1);
  mallopt(M_MMAP_MAX, 0);
  mallopt(M_TRIM_THRESHOLD, std::numeric_limits<int>::max());
}

//______________________________________________________________________________________
// Return the four key distributions, generated from the tuple count and the seed of `options`.
std::vector<KeyDistribution> generate_key_distributions(const BenchmarkOptions& options) {
  constexpr std::size_t kMeanMultiplicity = 8;
  const std::size_t tuple_count = options.tuple_count;
  const std::size_t repeated_key_count = std::max(std::size_t{1}, tuple_count / kMeanMultiplicity);
  const std::size_t heavy_key_tuple_count = std::max(std::size_t{1}, tuple_count / 10);

  std::vector<KeyDistribution> distributions{};
  distributions.push_back({.distribution_name = "unique",
                           .distinct_key_count = tuple_count,
                           .shuffled_build_tuples = dse::generate_build_tuples(
                               {.tuple_count = tuple_count, .multiplicity = 1, .seed = options.seed})});
  // Exponent 0 gives every key the same tuple count, up to one tuple, for every `--tuples` value.
  distributions.push_back(
      {.distribution_name = "multiplicity_8",
       .distinct_key_count = repeated_key_count,
       .shuffled_build_tuples = dse::generate_zipfian_build_tuples({.tuple_count = tuple_count,
                                                                    .distinct_key_count = repeated_key_count,
                                                                    .zipf_exponent = 0.0,
                                                                    .seed = options.seed})});
  distributions.push_back(
      {.distribution_name = "zipf_0.99",
       .distinct_key_count = repeated_key_count,
       .shuffled_build_tuples = dse::generate_zipfian_build_tuples({.tuple_count = tuple_count,
                                                                    .distinct_key_count = repeated_key_count,
                                                                    .zipf_exponent = 0.99,
                                                                    .seed = options.seed})});
  distributions.push_back(
      {.distribution_name = "heavy_hitter_10_percent",
       .distinct_key_count = tuple_count - heavy_key_tuple_count + 1,
       .shuffled_build_tuples = dse::generate_heavy_hitter_build_tuples(
           {.tuple_count = tuple_count, .heavy_key_tuple_count = heavy_key_tuple_count, .seed = options.seed})});
  return distributions;
}

//______________________________________________________________________________________
// Return the partition count that `kpi_bench` uses for `tuple_count` tuples: 256, or 1'024 beyond the L3 cache.
PartitionCount choose_partition_count(std::size_t tuple_count) {
  constexpr std::size_t kLargeTupleCount = 7'207'200;
  return PartitionCount::round_up(tuple_count >= kLargeTupleCount ? 1024 : 256);
}

//______________________________________________________________________________________
// Return the number of tuples in the largest of `partition_count` partitions of `build_tuples`.
std::size_t count_largest_partition_tuples(std::span<const BuildTuple> build_tuples, PartitionCount partition_count) {
  // `partition_tuple_counts[p]` = number of tuples seen so far whose key hash selects partition `p`.
  std::vector<std::size_t> partition_tuple_counts(partition_count.get_count(), 0);
  for (const BuildTuple& build_tuple : build_tuples) {
    ++partition_tuple_counts.at(partition_count.get_partition_index(dse::compute_key_hash(build_tuple.key)));
  }
  return std::ranges::max(partition_tuple_counts);
}

//______________________________________________________________________________________
// Return the median time in nanoseconds per tuple of `options.repetition_count` calls of `build_table`, after one
// unmeasured call that maps the memory. Destroying a table is not timed. Requires: `options` holds no zero count, which
// `BenchmarkOptions::parse` guarantees, and `build_table` builds from `options.tuple_count` tuples.
template <typename BuildTable>
double measure_build_nanoseconds_per_tuple(const BenchmarkOptions& options, BuildTable build_table) {
  std::vector<double> build_nanoseconds{};
  for (const std::size_t build_index : std::views::iota(std::size_t{0}, options.repetition_count + 1)) {
    const auto start_time = std::chrono::steady_clock::now();
    [[maybe_unused]] const auto table = build_table();
    const std::chrono::duration<double, std::nano> build_duration = std::chrono::steady_clock::now() - start_time;
    if (build_index > 0) {
      build_nanoseconds.push_back(build_duration.count());
    }
  }
  std::ranges::sort(build_nanoseconds);
  return build_nanoseconds.at(build_nanoseconds.size() / 2) / static_cast<double>(options.tuple_count);
}

//______________________________________________________________________________________
// Print the CSV rows of all build variants over `build_tuples` to `output`.
// Throws `std::runtime_error` if two variants disagree on the number of matches.
void print_build_side_rows(std::ostream& output, const BenchmarkOptions& options,
                           const BuildSideDescription& description, std::span<const BuildTuple> build_tuples,
                           std::span<const JoinKey> probe_keys, WorkerTeam& team, PerfCounterGroup& counters) {
  // `matches_per_probe_by_variant` holds the match rate of every variant measured so far.
  std::vector<double> matches_per_probe_by_variant{};

  // Build with `build_table` on `worker_count` workers, probe the table on one thread, and print the row.
  const auto print_variant_row = [&](std::string_view table_name, std::size_t worker_count, auto build_table) {
    if (worker_count > 1) {
      team.run_on_every_worker(dse::pin_calling_thread);
    }
    const double build_nanoseconds_per_tuple = measure_build_nanoseconds_per_tuple(options, build_table);
    const auto table = build_table();
    // The calling thread is worker 0 of the team, so a parallel build moved it to CPU 0.
    dse::pin_calling_thread(kSerialCpuIndex);
    const ProbeMeasurement probe_measurement =
        dse::measure_probes(probe_keys, options.repetition_count, counters,
                            [&table](JoinKey probe_key) { return table.count_matches(probe_key); });
    matches_per_probe_by_variant.push_back(probe_measurement.matches_per_probe);

    output << description.distribution_name << ',' << description.order_name << ',' << description.tuple_count << ','
           << description.largest_partition_tuple_count << ',' << table_name << ',' << worker_count << ','
           << build_nanoseconds_per_tuple << ',';
    dse::write_csv_fields(output, probe_measurement);
    output << '\n' << std::flush;  // So that a long run shows its progress.
  };

  const PartitionCount partition_count = choose_partition_count(description.tuple_count);
  print_variant_row("chained", 1, [&] { return ChainedHashTable{build_tuples}; });
  print_variant_row("unchained", 1, [&] { return UnchainedHashTable{build_tuples}; });
  if (dse::count_most_frequent_key_tuples(build_tuples) <= kMaxRobinHoodKeyTupleCount) {
    print_variant_row("robin_hood", 1, [&] { return RobinHoodHashTable{build_tuples}; });
  }
  print_variant_row("chained", kParallelWorkerCount, [&] { return ChainedHashTable{build_tuples, team}; });
  print_variant_row("unchained", kParallelWorkerCount, [&] {
    const PartitionedBuildSide build_side{build_tuples, partition_count, team};
    return UnchainedHashTable{build_side, team};
  });

  for (const double matches_per_probe : matches_per_probe_by_variant) {
    if (matches_per_probe != matches_per_probe_by_variant.front()) {
      throw std::runtime_error{"the build variants disagree on the number of matches"};
    }
  }
}

//______________________________________________________________________________________
// Print the header and the rows of every key distribution and input order to `output`.
void print_measurements(std::ostream& output, const BenchmarkOptions& options, PerfCounterGroup& counters) {
  constexpr std::array<NamedInputOrder, 3> kInputOrders{
      NamedInputOrder{.order_name = "shuffled", .input_order = BuildInputOrder::kShuffled},
      NamedInputOrder{.order_name = "sorted_by_key", .input_order = BuildInputOrder::kSortedByKey},
      NamedInputOrder{.order_name = "grouped_by_key", .input_order = BuildInputOrder::kGroupedByKey}};
  WorkerTeam team{kParallelWorkerCount};
  dse::pin_calling_thread(kSerialCpuIndex);

  output << "distribution,input_order,tuple_count,largest_partition_tuple_count,table,threads,build_ns_per_tuple,"
         << dse::kProbeMeasurementCsvHeader << '\n';
  for (const KeyDistribution& distribution : generate_key_distributions(options)) {
    const std::vector<JoinKey> probe_keys =
        dse::generate_probe_keys({.distinct_build_key_count = distribution.distinct_key_count,
                                  .probe_count = options.probe_count,
                                  .hit_fraction = 1.0,
                                  .seed = options.seed + 1});
    const std::size_t largest_partition_tuple_count =
        count_largest_partition_tuples(distribution.shuffled_build_tuples, choose_partition_count(options.tuple_count));
    for (const NamedInputOrder& named_order : kInputOrders) {
      const std::vector<BuildTuple> build_tuples =
          dse::arrange_build_tuples(distribution.shuffled_build_tuples, named_order.input_order);
      print_build_side_rows(output, options,
                            {.distribution_name = distribution.distribution_name,
                             .order_name = named_order.order_name,
                             .tuple_count = options.tuple_count,
                             .largest_partition_tuple_count = largest_partition_tuple_count},
                            build_tuples, probe_keys, team, counters);
    }
  }
}

}  // namespace

//______________________________________________________________________________________
// Print the measurements; return 1 if a measurement fails, 2 on invalid options.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  const auto parsed_options = BenchmarkOptions::parse(arguments);
  if (!parsed_options.has_value()) {
    std::cerr << BenchmarkOptions::kUsage << '\n';
    return 2;
  }
  keep_released_memory();
  try {
    PerfCounterGroup counters{};
    if (!counters.has_counters()) {
      std::cerr << "warning: hardware counters unavailable (see /proc/sys/kernel/perf_event_paranoid); "
                   "counter columns are 0\n";
    }
    print_measurements(std::cout, *parsed_options, counters);
  } catch (const std::exception& failure) {
    std::cerr << "error: " << failure.what() << '\n';
    return 1;
  }
  return 0;
}
