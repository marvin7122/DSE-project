// Measure the key performance indicators (KPIs) of the unchained hash table for the optimization loop in `research/`.
//
// One run prints one `metric,value` line per KPI. Each value is the median of `--repetitions` repetitions. The KPIs
// cover the paths that the paper optimizes, all but one on its table size (720'720 tuples of 32 bytes):
//   build_fresh_ns_per_tuple   single-threaded build into memory that the kernel has not mapped yet
//   build_reused_ns_per_tuple  the same build into memory that an earlier build has freed, as in Umbra, which keeps its
//                              memory instead of returning it to the kernel (Section 3.5)
//   build_parallel8_ns_per_tuple   collection into 256 partitions plus construction with 8 threads (Figure 12)
//   build_parallel16_ns_per_tuple  the same with 16 threads, one per physical core of the benchmark server
//   build_parallel1_large_ns_per_tuple  1 worker and ten times as many tuples, more than the L3 cache holds
//   build_parallel2_large_ns_per_tuple  the same with 2 workers (E028)
//   build_parallel8_large_ns_per_tuple  the same with 8 workers
//   probe_miss_ns         probe without a partner (the filter path, Figure 5 at selectivity 0)
//   probe_half_ns         half of the probes find a partner (unpredictable filter branch)
//   probe_hit_m1_ns       every probe finds exactly one partner (Figure 3 at multiplicity 1)
//   probe_hit_m8_ns       every probe finds eight partners (Figure 3 at multiplicity 8)
// The program exits with 1 if a probe returns a wrong match count, so that a broken optimization cannot report a time.

#include <malloc.h>  // mallopt, M_ARENA_MAX, M_MMAP_THRESHOLD, M_MMAP_MAX, M_TRIM_THRESHOLD

#include <algorithm>    // std::ranges::sort
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <functional>   // std::reference_wrapper
#include <iostream>     // std::cout, std::cerr
#include <limits>       // std::numeric_limits
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"       // dse::BenchmarkOptions
#include "join_tuple.h"              // dse::BuildTuple, dse::JoinKey
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::PartitionedBuildSide
#include "perf_counters.h"           // dse::PerfCounterGroup
#include "probe_measurement.h"       // dse::measure_probes
#include "thread_pinning.h"          // dse::pin_calling_thread
#include "unchained_hash_table.h"    // dse::UnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam
#include "workload.h"                // dse::generate_build_tuples, dse::generate_probe_keys

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::JoinKey;
using dse::PerfCounterGroup;
using dse::ProbeMeasurement;
using dse::UnchainedHashTable;

//______________________________________________________________________________________
// Make every large allocation from now on map fresh pages, and every release return them to the kernel.
//
// Without a fixed policy, glibc raises its `mmap` threshold after the first release, so early builds pay for page
// faults and later ones do not. The median of few repetitions then depends on the repetition count.
void use_fresh_memory_for_large_allocations() {
  constexpr int kMmapThresholdBytes = 1 << 20;
  mallopt(M_MMAP_THRESHOLD, kMmapThresholdBytes);
}

//______________________________________________________________________________________
// Make every allocation from now on come from memory that the process keeps after a release.
void keep_released_memory() {
  mallopt(M_MMAP_MAX, 0);
  mallopt(M_TRIM_THRESHOLD, std::numeric_limits<int>::max());
}

//______________________________________________________________________________________
// Return the median of `values`, which sorts them, or NaN (printed as "nan") if there are none. The repetition count
// is at least 1 (`BenchmarkOptions` rejects 0), so the check never fires; it is there because GCC 16 otherwise reports
// a null pointer dereference for the index into a possibly empty vector, which -Werror turns into a build failure.
// NaN instead of an exception, because `main` must not throw (clang-tidy bugprone-exception-escape).
double take_median(std::vector<double>& values) {
  if (values.empty()) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  std::ranges::sort(values);
  return values[values.size() / 2];
}

//______________________________________________________________________________________
// Return the median wall-clock time in nanoseconds per tuple of building a table from `build_tuples`,
// over `repetition_count` builds.
double measure_median_build_nanoseconds_per_tuple(const std::vector<BuildTuple>& build_tuples,
                                                  std::size_t repetition_count) {
  std::vector<double> build_nanoseconds_per_tuple{};
  for ([[maybe_unused]] const std::size_t repetition_index : std::views::iota(std::size_t{0}, repetition_count)) {
    const auto start_time = std::chrono::steady_clock::now();
    const UnchainedHashTable table{build_tuples};
    const std::chrono::duration<double, std::nano> elapsed_time = std::chrono::steady_clock::now() - start_time;
    build_nanoseconds_per_tuple.push_back(elapsed_time.count() / static_cast<double>(build_tuples.size()));
  }
  return take_median(build_nanoseconds_per_tuple);
}

//______________________________________________________________________________________
// Return the median wall-clock time in nanoseconds per tuple of collecting `build_tuples` into `partition_count`
// partitions and building a table from them with the workers of `team`, over `repetition_count` builds. Pins worker `w`
// to CPU `w`.
double measure_median_parallel_build_nanoseconds_per_tuple(const std::vector<BuildTuple>& build_tuples,
                                                           dse::PartitionCount partition_count, dse::WorkerTeam& team,
                                                           std::size_t repetition_count) {
  team.run_on_every_worker(dse::pin_calling_thread);

  std::vector<double> build_nanoseconds_per_tuple{};
  // The first build is not measured; it maps the memory that the measured builds reuse.
  for (const std::size_t build_index : std::views::iota(std::size_t{0}, repetition_count + 1)) {
    const auto start_time = std::chrono::steady_clock::now();
    const dse::PartitionedBuildSide build_side{build_tuples, partition_count, team};
    const UnchainedHashTable table{build_side, team};
    const std::chrono::duration<double, std::nano> elapsed_time = std::chrono::steady_clock::now() - start_time;
    if (build_index > 0) {
      build_nanoseconds_per_tuple.push_back(elapsed_time.count() / static_cast<double>(build_tuples.size()));
    }
  }
  return take_median(build_nanoseconds_per_tuple);
}

// Represents one probe KPI: which keys probe which table, and the match count that proves the probes correct.
struct ProbeKpi {
  std::string_view metric{};                               // The name in the `metric,value` output line.
  std::reference_wrapper<const UnchainedHashTable> table;  // The probed table.
  std::vector<JoinKey> probe_keys{};                       // The probe side.
  double expected_matches_per_probe{};                     // The matches per probe that the workload guarantees.
};

}  // namespace

//______________________________________________________________________________________
// Print the KPIs as `metric,value` lines; return 1 if any probe count is wrong, 2 on invalid options.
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

  // Workload with every key once; probes with 0 %, 50 % and 100 % hits.
  const std::vector<BuildTuple> unique_build_tuples =
      dse::generate_build_tuples({.tuple_count = options.tuple_count, .multiplicity = 1, .seed = options.seed});
  const UnchainedHashTable unique_key_table{unique_build_tuples};

  // Workload with every key eight times; every probe hits.
  const std::vector<BuildTuple> duplicate_build_tuples = dse::generate_build_tuples(
      {.tuple_count = options.tuple_count, .multiplicity = kHighMultiplicity, .seed = options.seed + 4});
  const UnchainedHashTable duplicate_key_table{duplicate_build_tuples};

  const std::vector<ProbeKpi> probe_kpis{
      {.metric = "probe_miss_ns",
       .table = unique_key_table,
       .probe_keys = dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count,
                                               .probe_count = options.probe_count,
                                               .hit_fraction = 0.0,
                                               .seed = options.seed + 1}),
       .expected_matches_per_probe = 0.0},
      {.metric = "probe_half_ns",
       .table = unique_key_table,
       .probe_keys = dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count,
                                               .probe_count = options.probe_count,
                                               .hit_fraction = 0.5,
                                               .seed = options.seed + 2}),
       .expected_matches_per_probe = 0.5},
      {.metric = "probe_hit_m1_ns",
       .table = unique_key_table,
       .probe_keys = dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count,
                                               .probe_count = options.probe_count,
                                               .hit_fraction = 1.0,
                                               .seed = options.seed + 3}),
       .expected_matches_per_probe = 1.0},
      {.metric = "probe_hit_m8_ns",
       .table = duplicate_key_table,
       .probe_keys = dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count / kHighMultiplicity,
                                               .probe_count = options.probe_count,
                                               .hit_fraction = 1.0,
                                               .seed = options.seed + 5}),
       .expected_matches_per_probe = static_cast<double>(kHighMultiplicity)}};

  use_fresh_memory_for_large_allocations();
  std::cout << "build_fresh_ns_per_tuple,"
            << measure_median_build_nanoseconds_per_tuple(unique_build_tuples, options.repetition_count) << '\n';
  keep_released_memory();
  // One unmeasured build maps the memory that the measured builds reuse.
  static_cast<void>(UnchainedHashTable{unique_build_tuples});
  std::cout << "build_reused_ns_per_tuple,"
            << measure_median_build_nanoseconds_per_tuple(unique_build_tuples, options.repetition_count) << '\n';
  for (const ProbeKpi& probe_kpi : probe_kpis) {
    const UnchainedHashTable& table = probe_kpi.table;
    const ProbeMeasurement measurement =
        dse::measure_probes(probe_kpi.probe_keys, options.repetition_count, counters,
                            [&table](JoinKey probe_key) { return table.count_matches(probe_key); });
    if (measurement.matches_per_probe != probe_kpi.expected_matches_per_probe) {
      std::cerr << "error: " << probe_kpi.metric << " found " << measurement.matches_per_probe
                << " matches per probe, expected " << probe_kpi.expected_matches_per_probe << '\n';
      return 1;
    }
    std::cout << probe_kpi.metric << ',' << measurement.nanoseconds_per_probe << '\n';
  }

  // Last, because the workers leave the CPU that the other KPIs are pinned to. A single arena lets all workers reuse
  // the memory of earlier builds. A parallel build is short, so more repetitions are needed for a stable median.
  mallopt(M_ARENA_MAX, 1);
  const std::size_t parallel_repetition_count = 5 * options.repetition_count;
  const dse::PartitionCount partition_count = dse::PartitionCount::round_up(256);
  dse::WorkerTeam team_of_8{8};
  std::cout << "build_parallel8_ns_per_tuple,"
            << measure_median_parallel_build_nanoseconds_per_tuple(unique_build_tuples, partition_count, team_of_8,
                                                                   parallel_repetition_count)
            << '\n';
  dse::WorkerTeam team_of_16{16};
  std::cout << "build_parallel16_ns_per_tuple,"
            << measure_median_parallel_build_nanoseconds_per_tuple(unique_build_tuples, partition_count, team_of_16,
                                                                   parallel_repetition_count)
            << '\n';

  // A build side that exceeds the L3 cache: ten times as many tuples, and four times as many partitions, the best
  // number for this size in experiment 011. One build takes ten times as long, so fewer repetitions give a stable
  // median. E028 adds the 1-worker and 2-worker variants, which E024 showed 5 to 15 % slower since E011.
  constexpr std::size_t kLargeSizeFactor = 10;
  const std::vector<BuildTuple> large_build_tuples = dse::generate_build_tuples(
      {.tuple_count = kLargeSizeFactor * options.tuple_count, .multiplicity = 1, .seed = options.seed + 6});
  const dse::PartitionCount large_partition_count = dse::PartitionCount::round_up(1024);
  dse::WorkerTeam team_of_1{1};
  std::cout << "build_parallel1_large_ns_per_tuple,"
            << measure_median_parallel_build_nanoseconds_per_tuple(large_build_tuples, large_partition_count, team_of_1,
                                                                   2 * options.repetition_count)
            << '\n';
  dse::WorkerTeam team_of_2{2};
  std::cout << "build_parallel2_large_ns_per_tuple,"
            << measure_median_parallel_build_nanoseconds_per_tuple(large_build_tuples, large_partition_count, team_of_2,
                                                                   2 * options.repetition_count)
            << '\n';
  std::cout << "build_parallel8_large_ns_per_tuple,"
            << measure_median_parallel_build_nanoseconds_per_tuple(large_build_tuples, large_partition_count, team_of_8,
                                                                   2 * options.repetition_count)
            << '\n';
  return 0;
}
