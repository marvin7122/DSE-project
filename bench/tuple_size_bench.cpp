// Measure from which tuple size on it pays off to link the build tuples (chained table, Figure 11 of Birler et al.)
// instead of copying them a second time to contiguous storage (unchained table, Figure 10). See Section 3.4.
//
// Both tables are built with one and with eight threads; worker `w` is pinned to CPU `w`. The probes use one thread,
// with one and with 16 build tuples per key, and every probe finds its key. The unchained build is measured with
// several partition counts, because the best one depends on the number of bytes.
//
// Output: CSV rows `tuple_bytes,table,measurement,partitions,nanoseconds` on standard output, with nanoseconds per
// build tuple or per probe. An unknown argument such as `--help` prints the options.

#include <malloc.h>  // mallopt, M_ARENA_MAX, M_MMAP_MAX, M_TRIM_THRESHOLD

#include <algorithm>    // std::ranges::sort, std::ranges::transform
#include <array>        // std::array
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <exception>    // std::exception
#include <iostream>     // std::cout, std::cerr, std::flush
#include <limits>       // std::numeric_limits
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <stdexcept>    // std::logic_error, std::runtime_error
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"       // dse::BenchmarkOptions
#include "chained_hash_table.h"      // dse::BasicChainedHashTable
#include "join_tuple.h"              // dse::SizedBuildTuple, dse::BuildTuple, dse::JoinKey
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::BasicPartitionedBuildSide
#include "perf_counters.h"           // dse::PerfCounterGroup
#include "probe_measurement.h"       // dse::measure_probes
#include "thread_pinning.h"          // dse::pin_calling_thread
#include "unchained_hash_table.h"    // dse::BasicUnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam
#include "workload.h"                // dse::generate_build_tuples, dse::generate_probe_keys

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::JoinKey;
using dse::PartitionCount;
using dse::PerfCounterGroup;
using dse::WorkerTeam;

//______________________________________________________________________________________
// Return the build side of the benchmark with `multiplicity` tuples per key, as tuples of type `Tuple`.
template <typename Tuple>
std::vector<Tuple> generate_tuples(const BenchmarkOptions& options, std::size_t multiplicity) {
  const std::vector<BuildTuple> narrow_tuples = dse::generate_build_tuples(
      {.tuple_count = options.tuple_count, .multiplicity = multiplicity, .seed = options.seed});
  std::vector<Tuple> build_tuples(narrow_tuples.size());
  std::ranges::transform(narrow_tuples, build_tuples.begin(), [](const BuildTuple& narrow_tuple) {
    return Tuple{.key = narrow_tuple.key, .payload = narrow_tuple.payload};
  });
  return build_tuples;
}

//______________________________________________________________________________________
// Return the median time per tuple of `build` over the repetitions of `options`, after one unmeasured call that maps
// the memory. `build` returns the table, whose release is not measured.
template <typename Build>
double measure_build(const BenchmarkOptions& options, Build build) {
  std::vector<double> nanoseconds_per_tuple{};
  for (const std::size_t build_index : std::views::iota(std::size_t{0}, options.repetition_count + 1)) {
    const auto start_time = std::chrono::steady_clock::now();
    const auto table = build();
    const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start_time;
    if (build_index > 0) {
      nanoseconds_per_tuple.push_back(duration.count() / static_cast<double>(options.tuple_count));
    }
  }
  // Never empty (the options reject 0 repetitions); without the check, GCC 16 reports a null pointer dereference for
  // the index into a possibly empty vector, which -Werror turns into a build failure.
  if (nanoseconds_per_tuple.empty()) {
    throw std::logic_error{"median of no measurements"};
  }
  std::ranges::sort(nanoseconds_per_tuple);
  return nanoseconds_per_tuple[nanoseconds_per_tuple.size() / 2];
}

//______________________________________________________________________________________
// Print the build times of both tables with the workers of `team`.
template <typename Tuple>
void print_build_times(std::ostream& output, const BenchmarkOptions& options, WorkerTeam& team) {
  const std::vector<Tuple> build_tuples = generate_tuples<Tuple>(options, 1);
  const auto print_row = [&](std::string_view table, std::size_t partition_count, double nanoseconds) {
    output << sizeof(Tuple) << ',' << table << ",build" << team.get_worker_count() << ',' << partition_count << ','
           << nanoseconds << '\n'
           << std::flush;
  };
  print_row("chained", 1,
            measure_build(options, [&] { return dse::BasicChainedHashTable<Tuple>{build_tuples, team}; }));
  constexpr std::array<std::size_t, 5> kPartitionCounts{64, 256, 1024, 2048, 4096};
  for (const std::size_t partition_count : kPartitionCounts) {
    print_row("unchained", partition_count, measure_build(options, [&] {
                const dse::BasicPartitionedBuildSide<Tuple> build_side{build_tuples,
                                                                       PartitionCount::round_up(partition_count), team};
                return dse::BasicUnchainedHashTable<Tuple>{build_side, team};
              }));
  }
}

//______________________________________________________________________________________
// Print the probe times of both tables with `multiplicity` build tuples per key; throw if a match count is wrong.
template <typename Tuple>
void print_probe_times(std::ostream& output, const BenchmarkOptions& options, std::size_t multiplicity,
                       PerfCounterGroup& counters) {
  const std::vector<Tuple> build_tuples = generate_tuples<Tuple>(options, multiplicity);
  const std::vector<JoinKey> probe_keys =
      dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count / multiplicity,
                                .probe_count = options.probe_count,
                                .hit_fraction = 1.0,
                                .seed = options.seed + 1});
  const auto print_row = [&](std::string_view table_name, const auto& table) {
    const dse::ProbeMeasurement measurement =
        dse::measure_probes(probe_keys, options.repetition_count, counters,
                            [&table](JoinKey probe_key) { return table.count_matches(probe_key); });
    if (measurement.matches_per_probe != static_cast<double>(multiplicity)) {
      throw std::runtime_error{"a table returned a wrong number of matches"};
    }
    output << sizeof(Tuple) << ',' << table_name << ",probe" << multiplicity << ",,"
           << measurement.nanoseconds_per_probe << '\n'
           << std::flush;
  };
  print_row("chained", dse::BasicChainedHashTable<Tuple>{build_tuples});
  print_row("unchained", dse::BasicUnchainedHashTable<Tuple>{build_tuples});
}

//______________________________________________________________________________________
// Print all measurements of one tuple size.
template <typename Tuple>
void print_measurements(std::ostream& output, const BenchmarkOptions& options, PerfCounterGroup& counters) {
  // The probes come first: the workers of a team leave the calling thread pinned to CPU 0.
  constexpr std::size_t kHighMultiplicity = 16;
  print_probe_times<Tuple>(output, options, 1, counters);
  print_probe_times<Tuple>(output, options, kHighMultiplicity, counters);
  for (const std::size_t worker_count : {std::size_t{1}, std::size_t{8}}) {
    WorkerTeam team{worker_count};
    team.run_on_every_worker(dse::pin_calling_thread);
    print_build_times<Tuple>(output, options, team);
  }
}

}  // namespace

//______________________________________________________________________________________
// Print the measurements; return 1 if a table returns a wrong result, 2 on invalid options.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  const auto parsed_options = BenchmarkOptions::parse(arguments);
  if (!parsed_options.has_value()) {
    std::cerr << BenchmarkOptions::kUsage << '\n';
    return 2;
  }
  // All builds reuse memory that the process already holds, as in `build_throughput_bench`.
  mallopt(M_ARENA_MAX, 1);
  mallopt(M_MMAP_MAX, 0);
  mallopt(M_TRIM_THRESHOLD, std::numeric_limits<int>::max());
  try {
    PerfCounterGroup counters{};
    std::cout << "tuple_bytes,table,measurement,partitions,nanoseconds\n";
    print_measurements<dse::SizedBuildTuple<32>>(std::cout, *parsed_options, counters);
    print_measurements<dse::SizedBuildTuple<64>>(std::cout, *parsed_options, counters);
    print_measurements<dse::SizedBuildTuple<128>>(std::cout, *parsed_options, counters);
    print_measurements<dse::SizedBuildTuple<256>>(std::cout, *parsed_options, counters);
  } catch (const std::exception& failure) {
    std::cerr << "error: " << failure.what() << '\n';
    return 1;
  }
  return 0;
}
