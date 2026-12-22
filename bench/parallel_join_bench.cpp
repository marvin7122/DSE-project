// Measure how the probe of the hash join scales with the number of threads (experiment 035): build each table once,
// then run `dse::parallel_hash_join` with 1 to 32 workers. The options are those of the other benchmarks (`--tuples`,
// `--probes`,
// `--repetitions`); every key has one build tuple.
//
// Output: one CSV row per table, hit rate and worker count, with the median time of one join divided by the number of
// probe tuples. Building the table and destroying the output are not measured. The program checks the number of joined
// tuples of every repetition and exits with 1 if it is wrong.

#include <algorithm>    // std::ranges::sort
#include <array>        // std::array
#include <chrono>       // std::chrono::steady_clock
#include <cmath>        // std::llround
#include <cstddef>      // std::size_t
#include <iostream>     // std::cout, std::cerr, std::flush
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"      // dse::BenchmarkOptions
#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "hash_join.h"              // dse::parallel_hash_join
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinedTuple, dse::ProbeTuple
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable
#include "worker_team.h"            // dse::WorkerTeam
#include "workload.h"               // dse::generate_build_tuples, dse::generate_probe_tuples

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::JoinedTuple;
using dse::ProbeTuple;
using dse::WorkerTeam;

// The hit rates and the worker counts of the benchmark grid.
constexpr std::array<double, 3> kHitFractions{0.0, 0.5, 1.0};
constexpr std::array<std::size_t, 6> kWorkerCounts{1, 2, 4, 8, 16, 32};

// Represents one generated probe side together with the output size that a correct join must produce from it.
struct ProbeSideForHitFraction {
  double hit_fraction{};                      // The share of probe tuples that find a match.
  std::vector<ProbeTuple> probe_tuples{};     // The probe tuples.
  std::size_t expected_output_tuple_count{};  // The number of probe tuples with a match.
};

//______________________________________________________________________________________
// Print one CSV row per probe side and worker count for the `Table` named `table_name`, and return whether every join
// produced the expected number of joined tuples.
template <typename Table>
bool print_scaling_rows(std::string_view table_name, std::span<const BuildTuple> build_tuples,
                        std::span<const ProbeSideForHitFraction> probe_sides, const BenchmarkOptions& options) {
  const Table table{build_tuples};
  for (const ProbeSideForHitFraction& probe_side : probe_sides) {
    for (const std::size_t worker_count : kWorkerCounts) {
      WorkerTeam team{worker_count};
      // `join_nanoseconds[r]` = the wall-clock time of repetition `r`.
      std::vector<double> join_nanoseconds{};
      join_nanoseconds.reserve(options.repetition_count);
      for ([[maybe_unused]] const std::size_t repetition_index :
           std::views::iota(std::size_t{0}, options.repetition_count)) {
        const auto start_time = std::chrono::steady_clock::now();
        const std::vector<std::vector<JoinedTuple>> joined_tuples_of_worker =
            dse::parallel_hash_join(table, probe_side.probe_tuples, team);
        const std::chrono::duration<double, std::nano> elapsed_time = std::chrono::steady_clock::now() - start_time;
        join_nanoseconds.push_back(elapsed_time.count());

        std::size_t output_tuple_count = 0;
        for (const std::vector<JoinedTuple>& joined_tuples : joined_tuples_of_worker) {
          output_tuple_count += joined_tuples.size();
        }
        if (output_tuple_count != probe_side.expected_output_tuple_count) {
          std::cerr << "error: the join over the " << table_name << " table produced " << output_tuple_count
                    << " joined tuples with " << worker_count << " workers, expected "
                    << probe_side.expected_output_tuple_count << '\n';
          return false;
        }
      }
      std::ranges::sort(join_nanoseconds);
      std::cout << table_name << ',' << probe_side.hit_fraction << ',' << build_tuples.size() << ',' << worker_count
                << ','
                << join_nanoseconds[join_nanoseconds.size() / 2] / static_cast<double>(probe_side.probe_tuples.size())
                << '\n'
                << std::flush;  // So that a long run shows its progress.
    }
  }
  return true;
}

}  // namespace

//______________________________________________________________________________________
// Print the CSV rows of all tables; return 1 if a join produces a wrong number of joined tuples, and 2 if the command
// line is invalid.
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

  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = options.tuple_count, .multiplicity = 1, .seed = options.seed});
  std::vector<ProbeSideForHitFraction> probe_sides{};
  probe_sides.reserve(kHitFractions.size());
  for (const double hit_fraction : kHitFractions) {
    probe_sides.push_back(ProbeSideForHitFraction{
        .hit_fraction = hit_fraction,
        .probe_tuples = dse::generate_probe_tuples({.distinct_build_key_count = options.tuple_count,
                                                    .probe_count = options.probe_count,
                                                    .hit_fraction = hit_fraction,
                                                    .seed = options.seed + 1}),
        .expected_output_tuple_count =
            static_cast<std::size_t>(std::llround(hit_fraction * static_cast<double>(options.probe_count)))});
  }

  std::cout << "table,hit_fraction,build_tuples,workers,join_ns_per_probe\n";
  const bool all_joins_are_correct =
      print_scaling_rows<dse::ChainedHashTable>("chained", build_tuples, probe_sides, options) &&
      print_scaling_rows<dse::UnchainedHashTable>("unchained", build_tuples, probe_sides, options) &&
      print_scaling_rows<dse::RobinHoodHashTable>("robin_hood", build_tuples, probe_sides, options);
  return all_joins_are_correct ? 0 : 1;
}
