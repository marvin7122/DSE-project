// Measure the parallel build of the unchained table on a chosen set of CPUs, to find out what limits it.
//
// The order of the CPUs decides which caches the workers share, and one process measures one variant, so that
// `perf stat` can count the memory traffic of exactly that variant. The mode `copy` copies large arrays on the same
// CPUs instead; its memory traffic is the reference for what the machine can move.
//
// Usage: placed_build_bench build|copy TUPLES PARTITIONS REPETITIONS CPU [CPU...]
// Output: one CSV row `mode,threads,nanoseconds_per_tuple,total_seconds` on standard output.

#include <malloc.h>  // mallopt, M_ARENA_MAX, M_MMAP_MAX, M_TRIM_THRESHOLD

#include <algorithm>     // std::ranges::copy, std::ranges::transform, std::min
#include <charconv>      // std::from_chars
#include <chrono>        // std::chrono::steady_clock
#include <cstddef>       // std::size_t
#include <exception>     // std::exception
#include <iostream>      // std::cout, std::cerr
#include <iterator>      // std::back_inserter
#include <limits>        // std::numeric_limits
#include <ranges>        // std::views::iota, std::views::drop, std::ranges::to
#include <span>          // std::span
#include <stdexcept>     // std::invalid_argument, std::runtime_error
#include <string>        // std::string
#include <string_view>   // std::string_view
#include <system_error>  // std::errc
#include <vector>        // std::vector

#include "join_tuple.h"              // dse::BuildTuple
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::PartitionedBuildSide
#include "thread_pinning.h"          // dse::pin_calling_thread
#include "unchained_hash_table.h"    // dse::UnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam
#include "workload.h"                // dse::generate_build_tuples

namespace {

using dse::BuildTuple;
using dse::PartitionCount;
using dse::PartitionedBuildSide;
using dse::UnchainedHashTable;
using dse::WorkerTeam;

//______________________________________________________________________________________
// Return the decimal number that `text` holds; throw `std::invalid_argument` if `text` holds anything else.
std::size_t parse_number(std::string_view text) {
  std::size_t parsed_value = 0;
  const auto [end, error] = std::from_chars(text.begin(), text.end(), parsed_value);
  if (error != std::errc{} || end != text.end()) {
    throw std::invalid_argument{"not a number: " + std::string{text}};
  }
  return parsed_value;
}

//______________________________________________________________________________________
// Make every allocation come from memory that the process keeps after a release, as in `build_throughput_bench`.
void keep_released_memory() {
  mallopt(M_ARENA_MAX, 1);
  mallopt(M_MMAP_MAX, 0);
  mallopt(M_TRIM_THRESHOLD, std::numeric_limits<int>::max());
}

//______________________________________________________________________________________
// Build the table once from `build_tuples`; throw if the table misses the first tuple.
void build_once(std::span<const BuildTuple> build_tuples, PartitionCount partition_count, WorkerTeam& team) {
  const PartitionedBuildSide build_side{build_tuples, partition_count, team};
  const UnchainedHashTable table{build_side, team};
  if (table.count_matches(build_tuples.front().key) != 1) {
    throw std::runtime_error{"the table does not hold the first build tuple exactly once"};
  }
}

//______________________________________________________________________________________
// Copy `source` to `target` once; every worker copies one contiguous part.
// Requires: both spans have the same size.
void copy_once(std::span<const BuildTuple> source, std::span<BuildTuple> target, WorkerTeam& team) {
  const std::size_t tuples_per_worker = (source.size() + team.get_worker_count() - 1) / team.get_worker_count();
  team.run_on_every_worker([source, target, tuples_per_worker](std::size_t worker_index) {
    const std::size_t first_index = std::min(worker_index * tuples_per_worker, source.size());
    const std::size_t tuple_count = std::min(tuples_per_worker, source.size() - first_index);
    std::ranges::copy(source.subspan(first_index, tuple_count), target.subspan(first_index).begin());
  });
}

//______________________________________________________________________________________
// Call `run_once` `repetition_count` times and print the CSV row of `mode` to `output`.
template <typename RunOnce>
void print_duration(std::ostream& output, std::string_view mode, std::size_t worker_count, std::size_t tuple_count,
                    std::size_t repetition_count, RunOnce run_once) {
  run_once();  // Maps the memory.
  const auto start_time = std::chrono::steady_clock::now();
  for ([[maybe_unused]] const std::size_t repetition_index : std::views::iota(std::size_t{0}, repetition_count)) {
    run_once();
  }
  const std::chrono::duration<double> duration = std::chrono::steady_clock::now() - start_time;
  constexpr double kNanosecondsPerSecond = 1e9;
  output << mode << ',' << worker_count << ','
         << duration.count() * kNanosecondsPerSecond / static_cast<double>(tuple_count * repetition_count) << ','
         << duration.count() << '\n';
}

//______________________________________________________________________________________
// Measure the variant that `arguments` (the command line without the program name) describes.
void run_benchmark(std::ostream& output, std::span<const std::string_view> arguments) {
  constexpr std::size_t kFirstCpuArgument = 4;
  if (arguments.size() <= kFirstCpuArgument || (arguments.front() != "build" && arguments.front() != "copy")) {
    throw std::invalid_argument{"usage: placed_build_bench build|copy TUPLES PARTITIONS REPETITIONS CPU [CPU...]"};
  }
  std::vector<std::size_t> numbers{};
  std::ranges::transform(arguments | std::views::drop(1), std::back_inserter(numbers), parse_number);
  const std::size_t tuple_count = numbers.at(0);
  const PartitionCount partition_count = PartitionCount::round_up(numbers.at(1));
  const std::size_t repetition_count = numbers.at(2);
  if (tuple_count == 0 || repetition_count == 0) {
    throw std::invalid_argument{"TUPLES and REPETITIONS must be at least 1"};
  }
  const std::span<const std::size_t> cpu_indexes = std::span{numbers}.subspan(kFirstCpuArgument - 1);

  WorkerTeam team{cpu_indexes.size()};
  team.run_on_every_worker(
      [cpu_indexes](std::size_t worker_index) { dse::pin_calling_thread(cpu_indexes[worker_index]); });
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = tuple_count, .multiplicity = 1, .seed = 42});

  if (arguments.front() == "build") {
    print_duration(output, "build", cpu_indexes.size(), tuple_count, repetition_count,
                   [&] { build_once(build_tuples, partition_count, team); });
  } else {
    std::vector<BuildTuple> copied_tuples(tuple_count);
    print_duration(output, "copy", cpu_indexes.size(), tuple_count, repetition_count,
                   [&] { copy_once(build_tuples, copied_tuples, team); });
  }
}

}  // namespace

//______________________________________________________________________________________
// Print the measurement; return 1 if the arguments are invalid or a build fails.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  keep_released_memory();
  try {
    run_benchmark(std::cout, arguments);
  } catch (const std::exception& failure) {
    std::cerr << "error: " << failure.what() << '\n';
    return 1;
  }
  return 0;
}
