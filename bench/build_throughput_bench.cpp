// Reproduce Figure 12 of Birler et al.: the build throughput in bytes per second by the number of threads.
//
// A parallel build has two parts that are timed separately: the collection, which copies the build side into hash
// partitions (Section 3.3.1), and the construction, which builds the table from the partitions (Sections 3.3.2 and
// 3.3.3). The throughput covers both. The paper does not state its partition count, so the benchmark sweeps it.
//
// Worker `w` is pinned to CPU `w`. On the benchmark server, CPUs 0 to 15 are the physical cores, so that hyperthreads
// take part only from 17 workers on. All builds reuse memory that the process already holds, as in Umbra, which keeps
// its memory instead of returning it to the kernel (Section 3.5).
//
// Output: one CSV row per build variant on standard output; an unknown argument such as `--help` prints the options.
// The program exits with 1 if a table misses a build tuple, so that a broken build cannot report a time.

#include <malloc.h>  // mallopt, M_ARENA_MAX, M_MMAP_MAX, M_TRIM_THRESHOLD

#include <algorithm>    // std::ranges::sort, std::ranges::all_of
#include <array>        // std::array
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <exception>    // std::exception
#include <iostream>     // std::cout, std::cerr, std::flush
#include <limits>       // std::numeric_limits
#include <ranges>       // std::views::iota, std::views::drop, std::views::stride, std::ranges::to
#include <span>         // std::span
#include <stdexcept>    // std::runtime_error
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"       // dse::BenchmarkOptions
#include "chained_hash_table.h"      // dse::ChainedHashTable
#include "join_tuple.h"              // dse::BuildTuple
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::PartitionedBuildSide
#include "thread_pinning.h"          // dse::pin_calling_thread
#include "unchained_hash_table.h"    // dse::UnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam
#include "workload.h"                // dse::generate_build_tuples

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::PartitionCount;
using dse::PartitionedBuildSide;
using dse::UnchainedHashTable;
using dse::WorkerTeam;

// Represents the durations of one build, or their medians over several builds.
struct BuildDurations {
  std::chrono::duration<double, std::nano> collection{};    // Copying the build side into partitions.
  std::chrono::duration<double, std::nano> construction{};  // Building the table from the partitions.
};

//______________________________________________________________________________________
// Make every allocation come from memory that the process keeps after a release. A single arena lets all workers reuse
// the memory of earlier builds; glibc would otherwise give every thread an arena of its own.
void keep_released_memory() {
  mallopt(M_ARENA_MAX, 1);
  mallopt(M_MMAP_MAX, 0);
  mallopt(M_TRIM_THRESHOLD, std::numeric_limits<int>::max());
}

//______________________________________________________________________________________
// Return the median of `durations`, which holds at least one element.
std::chrono::duration<double, std::nano> get_median(std::vector<std::chrono::duration<double, std::nano>> durations) {
  std::ranges::sort(durations);
  return durations.at(durations.size() / 2);
}

//______________________________________________________________________________________
// Throw unless `table` finds every 1000th tuple of `build_tuples`.
template <typename HashTable>
void check_table(const HashTable& table, std::span<const BuildTuple> build_tuples) {
  constexpr std::size_t kCheckedTupleDistance = 1000;
  const bool finds_every_tuple =
      std::ranges::all_of(build_tuples | std::views::stride(kCheckedTupleDistance),
                          [&table](const BuildTuple& tuple) { return table.count_matches(tuple.key) == 1; });
  if (!finds_every_tuple) {
    throw std::runtime_error{"a table does not hold every build tuple exactly once"};
  }
}

//______________________________________________________________________________________
// Collect and build once, and return how long both parts took. Releasing the memory is not timed.
BuildDurations time_build(std::span<const BuildTuple> build_tuples, PartitionCount partition_count, WorkerTeam& team) {
  const auto start_time = std::chrono::steady_clock::now();
  const PartitionedBuildSide build_side{build_tuples, partition_count, team};
  const auto collected_time = std::chrono::steady_clock::now();
  const UnchainedHashTable table{build_side, team};
  const auto built_time = std::chrono::steady_clock::now();
  check_table(table, build_tuples);
  return BuildDurations{.collection = collected_time - start_time, .construction = built_time - collected_time};
}

//______________________________________________________________________________________
// Return the medians over `repetition_count` builds, after one unmeasured build that maps the memory.
BuildDurations measure_build(std::span<const BuildTuple> build_tuples, PartitionCount partition_count, WorkerTeam& team,
                             std::size_t repetition_count) {
  static_cast<void>(time_build(build_tuples, partition_count, team));
  std::vector<std::chrono::duration<double, std::nano>> collections{};
  std::vector<std::chrono::duration<double, std::nano>> constructions{};
  for ([[maybe_unused]] const std::size_t repetition_index : std::views::iota(std::size_t{0}, repetition_count)) {
    const BuildDurations durations = time_build(build_tuples, partition_count, team);
    collections.push_back(durations.collection);
    constructions.push_back(durations.construction);
  }
  return BuildDurations{.collection = get_median(collections), .construction = get_median(constructions)};
}

//______________________________________________________________________________________
// Return the median duration of `repetition_count` parallel builds of the chained table, after one unmeasured build
// that maps the memory. The chained table needs no partitions, so its build is one part.
std::chrono::duration<double, std::nano> measure_chained_build(std::span<const BuildTuple> build_tuples,
                                                               WorkerTeam& team, std::size_t repetition_count) {
  std::vector<std::chrono::duration<double, std::nano>> durations{};
  for (const std::size_t build_index : std::views::iota(std::size_t{0}, repetition_count + 1)) {
    const auto start_time = std::chrono::steady_clock::now();
    const ChainedHashTable table{build_tuples, team};
    const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start_time;
    check_table(table, build_tuples);
    if (build_index > 0) {
      durations.push_back(duration);
    }
  }
  return get_median(durations);
}

//______________________________________________________________________________________
// Print one CSV row per table, thread count and partition count to `output`.
void print_measurements(std::ostream& output, const BenchmarkOptions& options) {
  constexpr std::array<std::size_t, 6> kWorkerCounts{1, 2, 4, 8, 16, 32};
  constexpr std::array<std::size_t, 6> kPartitionCounts{16, 64, 256, 1024, 4096, 16'384};
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = options.tuple_count, .multiplicity = 1, .seed = options.seed});
  const auto tuple_count = static_cast<double>(build_tuples.size());
  const auto byte_count = static_cast<double>(std::span{build_tuples}.size_bytes());

  output << "table,threads,partitions,collection_ns_per_tuple,construction_ns_per_tuple,gigabytes_per_second\n";
  for (const std::size_t worker_count : kWorkerCounts) {
    WorkerTeam team{worker_count};
    team.run_on_every_worker(dse::pin_calling_thread);
    // Chained rows leave the columns `partitions` and `collection_ns_per_tuple` empty.
    const auto chained_duration = measure_chained_build(build_tuples, team, options.repetition_count);
    output << "chained," << worker_count << ",,," << chained_duration.count() / tuple_count << ','
           << byte_count / chained_duration.count() << '\n'
           << std::flush;
    for (const std::size_t partition_count : kPartitionCounts) {
      const BuildDurations durations =
          measure_build(build_tuples, PartitionCount::round_up(partition_count), team, options.repetition_count);
      // Bytes per nanosecond are gigabytes per second.
      output << "unchained," << worker_count << ',' << partition_count << ','
             << durations.collection.count() / tuple_count << ',' << durations.construction.count() / tuple_count << ','
             << byte_count / (durations.collection + durations.construction).count() << '\n'
             << std::flush;
    }
  }
}

}  // namespace

//______________________________________________________________________________________
// Print the measurements; return 1 if a build or the pinning fails, 2 on invalid options.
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
    print_measurements(std::cout, *parsed_options);
  } catch (const std::exception& failure) {
    std::cerr << "error: " << failure.what() << '\n';
    return 1;
  }
  return 0;
}
