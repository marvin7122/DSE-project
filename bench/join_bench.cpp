// Measure the hash-join operator of experiment 034 (research/experiments/034-hash-join-operator/README.md): build
// each of the three tables, then probe with `dse::hash_join`, which materializes one 16-byte `JoinedTuple` per
// match, instead of only counting matches as the other probe benchmarks do.
//
// The grid is: 720'720 build tuples by default (the `--tuples` option; pass 7'207'200 for the large setup that
// exceeds the L3 cache), multiplicity 1 and 8 (build tuples per distinct key), hit fraction 0, 0.05, 0.1, 0.25, 0.5 and
// 1 (share of the 4'194'304 default probe tuples that find a join partner; `--probes` and `--repetitions` as in the
// other benchmarks). Every hit probe key has exactly `multiplicity` join partners, so a measurement must produce
// exactly `round(hit_fraction * probe_count) * multiplicity` joined tuples; the program checks the count of
// every repetition before it prints the row, and exits 1 on a mismatch, so a broken join cannot report a time.
//
// Timing: the build in each row is one single run of that row's build, as in the figure benchmarks, so that a
// row's end-to-end time pairs one build with the join over the table of that build; the join time is the median of
// `--repetitions` repetitions of probe-plus-materialize over all probe tuples (building excluded, destroying the
// output vector excluded). `join_ns_per_output_tuple` is `nan` when the output is empty (hit fraction 0), because
// no per-output cost exists then.
//
// Output: one CSV row per table, multiplicity and hit fraction on standard output; an unknown argument such as
// `--help` prints the options. The last column, `end_to_end_gb_per_s`, is the end-to-end throughput of one join
// execution in decimal gigabytes per second (1 GB = 10^9 bytes), defined as
//
//   (build input bytes + probe input bytes + output bytes) / (build time + median join time)
//
// with build input bytes = build tuple count * 32 bytes (`BuildTuple`), probe input bytes = probe tuple count *
// 16 bytes (`ProbeTuple`) and output bytes = joined tuple count * 16 bytes (`JoinedTuple`). The numerator counts
// only the bytes that enter and leave the operator, not the bytes that the probe reads inside the table, so the
// column compares whole join executions and is not a memory-bandwidth measurement.

#include <algorithm>    // std::ranges::sort
#include <array>        // std::array
#include <chrono>       // std::chrono::steady_clock
#include <cmath>        // std::llround
#include <cstddef>      // std::size_t
#include <iostream>     // std::cout, std::cerr, std::flush
#include <limits>       // std::numeric_limits
#include <optional>     // std::optional, std::nullopt
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"      // dse::BenchmarkOptions
#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "hash_join.h"              // dse::hash_join
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinedTuple, dse::ProbeTuple
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable
#include "workload.h"               // dse::generate_build_tuples, dse::generate_probe_tuples

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinedTuple;
using dse::ProbeTuple;
using dse::RobinHoodHashTable;
using dse::UnchainedHashTable;

// Represents one generated probe side together with the output size that a correct join must produce from it.
struct ProbeSideForHitFraction {
  double hit_fraction{};                      // The share of probe tuples that find a join partner.
  std::vector<ProbeTuple> probe_tuples{};     // The probe tuples, with the row number as payload.
  std::size_t expected_output_tuple_count{};  // Hitting probe tuples times the multiplicity.
};

// Represents the times of one table on one probe side.
struct JoinMeasurement {
  double build_nanoseconds{};        // Wall-clock time of the single build.
  double median_join_nanoseconds{};  // Median wall-clock time of one probe-plus-materialize pass.
  std::size_t output_tuple_count{};  // The verified number of joined tuples of every repetition.
};

// The multiplicities and hit fractions of the benchmark grid.
constexpr std::array<std::size_t, 2> kMultiplicities{1, 8};
constexpr std::array<double, 6> kHitFractions{0.0, 0.05, 0.1, 0.25, 0.5, 1.0};

//______________________________________________________________________________________
// Return the wall-clock time in nanoseconds between `start_time` and `end_time`.
double get_elapsed_nanoseconds(std::chrono::steady_clock::time_point start_time,
                               std::chrono::steady_clock::time_point end_time) {
  const std::chrono::duration<double, std::nano> elapsed_time = end_time - start_time;
  return elapsed_time.count();
}

//______________________________________________________________________________________
// Return the number of hitting probe tuples that `generate_probe_tuples` produces for `hit_fraction` and
// `probe_count`: exactly `round(hit_fraction * probe_count)`, as `generate_probe_keys` defines the hit count.
std::size_t get_expected_hit_count(double hit_fraction, std::size_t probe_count) {
  return static_cast<std::size_t>(std::llround(hit_fraction * static_cast<double>(probe_count)));
}

//______________________________________________________________________________________
// Build a `Table` from `build_tuples`, then run `hash_join` over `probe_side.probe_tuples`
// `repetition_count` times and return the build time and the median join time. Return no measurement when a
// repetition produces a joined tuple count other than `probe_side.expected_output_tuple_count`, so that the
// caller reports no time for a wrong join.
// Requires: `build_tuples` and `probe_side.probe_tuples` are not empty, and `repetition_count >= 1`; the
// benchmark options reject zero counts.
template <typename Table>
std::optional<JoinMeasurement> measure_join(std::span<const BuildTuple> build_tuples,
                                            const ProbeSideForHitFraction& probe_side, std::size_t repetition_count) {
  const auto build_start_time = std::chrono::steady_clock::now();
  const Table table{build_tuples};
  const auto build_end_time = std::chrono::steady_clock::now();

  // `join_nanoseconds[r]` = the wall-clock time of repetition `r` of probe-plus-materialize.
  std::vector<double> join_nanoseconds{};
  join_nanoseconds.reserve(repetition_count);
  std::size_t output_tuple_count = 0;
  for ([[maybe_unused]] const std::size_t repetition_index : std::views::iota(std::size_t{0}, repetition_count)) {
    const auto join_start_time = std::chrono::steady_clock::now();
    const std::vector<JoinedTuple> joined_tuples = dse::hash_join(table, probe_side.probe_tuples);
    const auto join_end_time = std::chrono::steady_clock::now();

    if (joined_tuples.size() != probe_side.expected_output_tuple_count) {
      std::cerr << "error: a join produced " << joined_tuples.size() << " joined tuples, expected "
                << probe_side.expected_output_tuple_count << " at hit fraction " << probe_side.hit_fraction << '\n';
      return std::nullopt;
    }
    output_tuple_count = joined_tuples.size();
    join_nanoseconds.push_back(get_elapsed_nanoseconds(join_start_time, join_end_time));
  }

  // The median repetition by time; for an even count, the upper of the two middle repetitions, as in
  // `measure_probes`.
  std::ranges::sort(join_nanoseconds);
  return JoinMeasurement{.build_nanoseconds = get_elapsed_nanoseconds(build_start_time, build_end_time),
                         .median_join_nanoseconds = join_nanoseconds[join_nanoseconds.size() / 2],
                         .output_tuple_count = output_tuple_count};
}

//______________________________________________________________________________________
// Print one CSV row for the `Table` named `table_name` on each probe side of `probe_sides`, over the build side
// `build_tuples` with `multiplicity` tuples per key, and return whether every join produced its expected
// joined tuple count.
template <typename Table>
bool print_join_rows(std::string_view table_name, std::span<const BuildTuple> build_tuples, std::size_t multiplicity,
                     std::span<const ProbeSideForHitFraction> probe_sides, const BenchmarkOptions& options) {
  for (const ProbeSideForHitFraction& probe_side : probe_sides) {
    const std::optional<JoinMeasurement> measurement =
        measure_join<Table>(build_tuples, probe_side, options.repetition_count);
    if (!measurement.has_value()) {
      std::cerr << "error: the join over the " << table_name << " table disagrees at multiplicity " << multiplicity
                << '\n';
      return false;
    }

    const auto build_tuple_count = static_cast<double>(build_tuples.size());
    const auto probe_tuple_count = static_cast<double>(probe_side.probe_tuples.size());
    const double join_nanoseconds_per_output_tuple =
        measurement->output_tuple_count > 0
            ? measurement->median_join_nanoseconds / static_cast<double>(measurement->output_tuple_count)
            : std::numeric_limits<double>::quiet_NaN();
    // End-to-end throughput as defined in the file comment: operator input and output bytes over build plus join
    // time. Bytes per nanosecond and gigabytes per second are the same number, because both scale by 10^9.
    const double build_input_bytes = build_tuple_count * static_cast<double>(sizeof(BuildTuple));
    const double probe_input_bytes = probe_tuple_count * static_cast<double>(sizeof(ProbeTuple));
    const double output_bytes =
        static_cast<double>(measurement->output_tuple_count) * static_cast<double>(sizeof(JoinedTuple));
    const double end_to_end_bytes = build_input_bytes + probe_input_bytes + output_bytes;
    const double end_to_end_gigabytes_per_second =
        end_to_end_bytes / (measurement->build_nanoseconds + measurement->median_join_nanoseconds);

    std::cout << table_name << ',' << multiplicity << ',' << probe_side.hit_fraction << ',' << build_tuples.size()
              << ',' << probe_side.probe_tuples.size() << ',' << measurement->output_tuple_count << ','
              << measurement->build_nanoseconds / build_tuple_count << ','
              << measurement->median_join_nanoseconds / probe_tuple_count << ',' << join_nanoseconds_per_output_tuple
              << ',' << end_to_end_gigabytes_per_second << '\n'
              << std::flush;  // So that a long run shows its progress.
  }
  return true;
}

}  // namespace

//______________________________________________________________________________________
// Print one CSV row per table, multiplicity and hit fraction; return 1 if a join produces a wrong joined tuple
// count, and 2 if the command line is invalid.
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

  std::cout << "table,multiplicity,hit_fraction,build_tuples,probe_tuples,output_tuples,build_ns_per_tuple,"
               "join_ns_per_probe,join_ns_per_output_tuple,end_to_end_gb_per_s\n";
  for (const std::size_t multiplicity : kMultiplicities) {
    if (options.tuple_count % multiplicity != 0) {
      std::cerr << "skipping multiplicity " << multiplicity << ": " << options.tuple_count
                << " tuples are not divisible by it\n";
      continue;
    }
    const std::vector<BuildTuple> build_tuples = dse::generate_build_tuples(
        {.tuple_count = options.tuple_count, .multiplicity = multiplicity, .seed = options.seed});

    // One probe side per hit fraction, generated once per multiplicity and shared by all three tables, so that
    // the tables join exactly the same probe tuples. Not timed.
    std::vector<ProbeSideForHitFraction> probe_sides{};
    probe_sides.reserve(kHitFractions.size());
    for (const double hit_fraction : kHitFractions) {
      probe_sides.push_back(ProbeSideForHitFraction{
          .hit_fraction = hit_fraction,
          .probe_tuples = dse::generate_probe_tuples({.distinct_build_key_count = options.tuple_count / multiplicity,
                                                      .probe_count = options.probe_count,
                                                      .hit_fraction = hit_fraction,
                                                      .seed = options.seed + 1}),
          .expected_output_tuple_count = get_expected_hit_count(hit_fraction, options.probe_count) * multiplicity});
    }

    const bool chained_rows_are_correct =
        print_join_rows<ChainedHashTable>("chained", build_tuples, multiplicity, probe_sides, options);
    const bool unchained_rows_are_correct =
        print_join_rows<UnchainedHashTable>("unchained", build_tuples, multiplicity, probe_sides, options);
    const bool robin_hood_rows_are_correct =
        print_join_rows<RobinHoodHashTable>("robin_hood", build_tuples, multiplicity, probe_sides, options);
    if (!chained_rows_are_correct || !unchained_rows_are_correct || !robin_hood_rows_are_correct) {
      return 1;
    }
  }
  return 0;
}
